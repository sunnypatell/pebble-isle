// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// sfx recipes, pre-rendered once at init into mono s16. aim: crisp, tactile, premium.
// frequently repeated sounds get round-robin variants plus per-play pitch spread.
#include "audio_engine.h"
#include "audio_dsp.h"

typedef int (*SfxFn)(float* o, float sr);

// round-robin variant being rendered; recipes fold it into seeds and a few parameters
static int s_var;
static inline uint32_t SEED(uint32_t x) { return s_var ? (x ^ 0x5bd1e995u) * (2654435761u + 2u * (uint32_t)s_var) : x; }
static inline float VARF(float amt) { return 1.0f + amt * (float)s_var; }

// ---------------------------------------------------------------- building blocks

static inline float blep(float t, float dt) {
    if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0;
}

static inline float saw_blep(float ph, float dt) { return 2.0f * ph - 1.0f - blep(ph, dt); }

static inline float sq_blep(float ph, float dt) {
    float v = ph < 0.5f ? 1.0f : -1.0f;
    v += blep(ph, dt);
    float p2 = ph + 0.5f;
    if (p2 >= 1.0f) p2 -= 1.0f;
    v -= blep(p2, dt);
    return v;
}

// struck tone (bell / tine) added at t0. bright scales the inharmonic strike partials.
static void add_bell(float* o, int n, float sr, float t0, float f, float amp, float decay, float bright) {
    const float r[5] = {1.0f, 2.0f, 3.0f, 2.76f, 5.40f};
    const float a[5] = {1.0f, 0.24f, 0.06f, 0.26f, 0.12f};
    const float d[5] = {1.0f, 0.5f, 0.3f, 0.12f, 0.06f};
    int i0 = (int)(t0 * sr);
    for (int k = 0; k < 5; k++) {
        float fk = f * r[k];
        if (fk > sr * 0.45f) continue;
        float ak = amp * a[k] * (k == 0 ? 1.0f : bright);
        float dk = dsp_exp(-1.0f / (decay * d[k] * sr));
        float e = ak;
        double w = 6.283185307179586 * fk / sr;
        float c = (float)cos(w), s = (float)sin(w), re = 1.0f, im = 0;
        float att = 0;
        for (int i = i0; i < n && e > 1e-4f; i++) {
            o[i] += e * (att < 1.0f ? att : 1.0f) * im;
            att += 1.0f / 24.0f;
            float nre = re * c - im * s;
            im = re * s + im * c;
            re = nre;
            e *= dk;
        }
    }
}

// sine sweep f0 -> f1 (exponential) with attack + exp decay, optional 3rd harmonic
static void add_chirp(float* o, int n, float sr, float t0, float dur, float f0, float f1, float amp, float atk, float decay, float h3) {
    int i0 = (int)(t0 * sr), len = (int)(dur * sr);
    float ph = 0, lr = logf(f1 / f0);
    for (int i = 0; i < len && i0 + i < n; i++) {
        float t = (float)i / sr, u = t / dur;
        float f = f0 * dsp_exp(lr * u);
        ph += f / sr;
        if (ph >= 1.0f) ph -= 1.0f;
        float e = amp * env_ar(t, atk, decay);
        o[i0 + i] += e * (dsp_sin(ph) + h3 * dsp_sin(ph * 3.0f));
    }
}

static void add_noise(float* o, int n, float sr, float t0, float amp, float atk, float decay, float fc, float q, int hp, uint32_t seed) {
    DspBiquad f;
    if (hp) bq_hp(&f, fc, q, sr); else bq_bp(&f, fc, q, sr);
    uint32_t s = seed;
    int i0 = (int)(t0 * sr), len = (int)((atk + decay * 7.0f) * sr);
    for (int i = 0; i < len && i0 + i < n; i++) {
        float t = (float)i / sr;
        o[i0 + i] += bq_run(&f, dsp_noise(&s)) * amp * env_ar(t, atk, decay);
    }
}

// formant voice with jitter, shimmer and aspiration. keyframes are linearly interpolated.
typedef struct { float t, f0, f1, f2, f3, amp, breath; } VKey;

static void vox(float* o, int n, float sr, const VKey* k, int nk, float vib_c, float vib_r, float gain, uint32_t seed, float nasal, float tilt_hz) {
    // crowd singers (low gain) drop the fixed 4th formant; nobody hears it in a crowd
    int nf = gain < 0.2f ? 3 : 4;
    DspSvf fm[4] = {{0}};
    DspOnePole tilt; op_lp_set(&tilt, tilt_hz, sr); tilt.z = 0;
    DspOnePole tilt2; op_lp_set(&tilt2, tilt_hz * 2.5f, sr); tilt2.z = 0;
    DspOnePole bl; op_lp_set(&bl, 6000.0f, sr); bl.z = 0;
    DspOnePole jit; op_lp_set(&jit, 18.0f, sr / 32.0f); jit.z = 0;
    DspOnePole shm; op_lp_set(&shm, 30.0f, sr / 32.0f); shm.z = 0;
    float jt = 0, sh = 1.0f;
    uint32_t s = seed;
    float ph = 0;
    int j = 0;
    float tend = k[nk - 1].t;
    float g[4] = {1.0f, nasal > 0 ? 0.15f : 0.55f, nasal > 0 ? 0.07f : 0.22f, nasal > 0 ? 0.03f : 0.08f};
    float t = 0, dts = 1.0f / sr, u = 0, du = 0, vph = 0;
    j = -1;
    for (int i = 0; i < n && t <= tend; i++, t += dts) {
        // keyframe segment: the interpolation weight advances without a per-sample divide
        if (j < 0 || (j < nk - 2 && t >= k[j + 1].t)) {
            while (j < nk - 2 && (j < 0 || t >= k[j + 1].t)) j++;
            float len = k[j + 1].t - k[j].t;
            u = (t - k[j].t) / len;
            du = dts / len;
        }
        float uu = u > 1.0f ? 1.0f : u;
        u += du;
        float f0 = dsp_lerp(k[j].f0, k[j + 1].f0, uu);
        float amp = dsp_lerp(k[j].amp, k[j + 1].amp, uu);
        float br = dsp_lerp(k[j].breath, k[j + 1].breath, uu);
        if ((i & 31) == 0) {
            float F1 = dsp_lerp(k[j].f1, k[j + 1].f1, uu);
            float F2 = dsp_lerp(k[j].f2, k[j + 1].f2, uu);
            float F3 = dsp_lerp(k[j].f3, k[j + 1].f3, uu);
            svf_set(&fm[0], F1, F1 / 80.0f, sr);
            svf_set(&fm[1], F2, F2 / 110.0f, sr);
            svf_set(&fm[2], F3, F3 / 160.0f, sr);
            svf_set(&fm[3], 3600.0f, 3600.0f / 250.0f, sr);
            // jitter and shimmer drift at control rate
            jt = op_lp(&jit, dsp_noise(&s)) * 0.06f;
            sh = 1.0f + op_lp(&shm, dsp_noise(&s)) * 0.5f;
        }
        vph += vib_r * dts;
        if (vph >= 1.0f) vph -= 1.0f;
        float vib = 1.0f + vib_c * 0.000578f * dsp_sinp(vph) + jt;
        float dt = f0 * vib / sr;
        ph += dt;
        if (ph >= 1.0f) ph -= 1.0f;
        float src = op_lp(&tilt2, op_lp(&tilt, saw_blep(ph, dt))) * amp * sh * 4.0f;
        // aspiration is pulsed by the glottal cycle, like a real voice
        float asp = op_lp(&bl, dsp_noise(&s)) * (br + amp * 0.08f * (ph < 0.4f ? 1.0f : 0.3f));
        float x = src + asp, y = 0;
        for (int q = 0; q < nf; q++) {
            float b;
            svf_run(&fm[q], x, &b, NULL);
            y += g[q] * fm[q].k * b;
        }
        o[i] += gain * y;
    }
}

// ---------------------------------------------------------------- ui

static int s_ui_move(float* o, float sr) {
    int n = (int)(0.03f * sr);
    uint32_t s = SEED(11);
    float f = 3100.0f * VARF(0.03f);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        o[i] = dsp_sin(f * t) * dsp_exp(-t / 0.0035f) * 0.8f + dsp_sin(f * 0.5f * t) * dsp_exp(-t / 0.006f) * 0.35f
             + 0.12f * dsp_noise(&s) * dsp_exp(-t / 0.0004f);
    }
    dsp_fade(o, n, 3, 48);
    return n;
}

static int s_ui_select(float* o, float sr) {
    int n = (int)(0.36f * sr);
    add_bell(o, n, sr, 0.0f, 1318.5f, 0.75f, 0.12f, 0.45f);
    add_bell(o, n, sr, 0.055f, 1760.0f, 1.0f, 0.22f, 0.5f);
    // a soft low "thock" under the chime makes the click feel physical
    add_chirp(o, n, sr, 0.0f, 0.05f, 260.0f, 170.0f, 0.5f, 0.001f, 0.012f, 0);
    add_noise(o, n, sr, 0.0f, 0.25f, 0.0005f, 0.0015f, 4000.0f, 0.8f, 0, SEED(12));
    dsp_fade(o, n, 0, (int)(0.05f * sr));
    return n;
}

static int s_ui_back(float* o, float sr) {
    int n = (int)(0.24f * sr);
    add_chirp(o, n, sr, 0.0f, 0.09f, 1174.7f, 1160.0f, 0.65f, 0.002f, 0.035f, 0.06f);
    add_chirp(o, n, sr, 0.05f, 0.18f, 880.0f, 870.0f, 0.8f, 0.002f, 0.055f, 0.06f);
    add_chirp(o, n, sr, 0.0f, 0.05f, 220.0f, 150.0f, 0.4f, 0.001f, 0.012f, 0);
    dsp_fade(o, n, 0, (int)(0.03f * sr));
    return n;
}

static int s_ui_error(float* o, float sr) {
    int n = (int)(0.28f * sr);
    DspBiquad lp; bq_lp(&lp, 650.0f, 0.75f, sr);
    float p1 = 0, p2 = 0;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float e = 0, fm = 1.0f;
        if (t < 0.075f) e = (t < 0.003f ? t / 0.003f : 1.0f) * (t > 0.06f ? (0.075f - t) / 0.015f : 1.0f);
        else if (t >= 0.115f && t < 0.21f) { float u = t - 0.115f; e = (u < 0.003f ? u / 0.003f : 1.0f) * (u > 0.075f ? (0.095f - u) / 0.02f : 1.0f); fm = 0.94f; }
        float d1 = 147.0f * fm / sr, d2 = 152.0f * fm / sr;
        p1 += d1; if (p1 >= 1) p1 -= 1;
        p2 += d2; if (p2 >= 1) p2 -= 1;
        o[i] = bq_run(&lp, (sq_blep(p1, d1) + 0.7f * sq_blep(p2, d2)) * e);
    }
    return n;
}

static int s_ui_toggle(float* o, float sr) {
    int n = (int)(0.05f * sr);
    uint32_t s = SEED(21);
    DspBiquad b1; bq_bp(&b1, 3400.0f, 2.2f, sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float x = dsp_noise(&s);
        float e = dsp_exp(-t / 0.0012f) + (t > 0.016f ? 0.5f * dsp_exp(-(t - 0.016f) / 0.001f) : 0);
        o[i] = bq_run(&b1, x) * e * 2.2f + dsp_sin(1500.0f * t) * dsp_exp(-t / 0.005f) * 0.35f;
    }
    return n;
}

// ---------------------------------------------------------------- match flow

static int s_count_beep(float* o, float sr) {
    int n = (int)(0.18f * sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float e = (t < 0.002f ? t / 0.002f : 1.0f) * (t > 0.12f ? dsp_exp(-(t - 0.12f) / 0.015f) : 1.0f);
        o[i] = e * (dsp_sin(880.0f * t) + 0.18f * dsp_sin(1760.0f * t) + 0.05f * dsp_sin(2640.0f * t));
    }
    return n;
}

static int s_count_go(float* o, float sr) {
    int n = (int)(0.55f * sr);
    // no third: it has to sit on a minor song as well as a major one
    const float fr[3] = {1760.0f, 2637.0f, 3520.0f};
    const float am[3] = {1.0f, 0.42f, 0.2f};
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float x = 0;
        float e = (t < 0.002f ? t / 0.002f : 1.0f) * (t > 0.3f ? dsp_exp(-(t - 0.3f) / 0.07f) : 1.0f);
        for (int k = 0; k < 3; k++) x += am[k] * (dsp_sin(fr[k] * t) + 0.12f * dsp_sin(2.0f * fr[k] * t));
        o[i] = x * e * 0.8f + dsp_sin(880.0f * t) * e * 0.45f;
    }
    // airy lift that blooms right after the hit
    DspSvf sv = {0};
    uint32_t s = SEED(33);
    for (int i = 0; i < (int)(0.3f * sr); i++) {
        float t = (float)i / sr;
        if ((i & 15) == 0) svf_set(&sv, dsp_elerp(1500.0f, 7000.0f, t / 0.3f), 1.0f, sr);
        float bp;
        svf_run(&sv, dsp_noise(&s), &bp, NULL);
        o[i] += bp * sv.k * env_ar(t, 0.06f, 0.06f) * 0.18f;
    }
    return n;
}

static int s_whistle(float* o, float sr) {
    int n = (int)(0.6f * sr);
    uint32_t s = SEED(44);
    DspBiquad bp; bq_bp(&bp, 2950.0f, 4.0f, sr);
    float ph = 0;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float trill = dsp_sin(37.0f * t);
        float f = 2950.0f + 160.0f * trill - 240.0f * dsp_exp(-t / 0.02f);
        ph += f / sr;
        if (ph >= 1) ph -= 1;
        float am = 0.8f + 0.2f * trill;
        float e = (t < 0.01f ? t / 0.01f : 1.0f) * (t > 0.48f ? dsp_exp(-(t - 0.48f) / 0.03f) : 1.0f);
        o[i] = e * (am * (dsp_sin(ph) + 0.12f * dsp_sin(ph * 2.0f)) + 0.3f * bq_run(&bp, dsp_noise(&s)));
    }
    return n;
}

static int s_tick(float* o, float sr) {
    int n = (int)(0.06f * sr);
    uint32_t s = SEED(55);
    float k = s_var ? 0.8f : 1.0f;   // variant 1 is the "tock"
    DspBiquad bp; bq_bp(&bp, 3300.0f * k, 4.0f, sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        o[i] = bq_run(&bp, dsp_noise(&s)) * dsp_exp(-t / 0.0028f) * 2.5f + dsp_sin(2150.0f * k * t) * dsp_exp(-t / 0.007f) * 0.55f
             + dsp_sin(4350.0f * k * t) * dsp_exp(-t / 0.0035f) * 0.25f;
    }
    return n;
}

static int s_timeup(float* o, float sr) {
    int n = (int)(0.95f * sr);
    DspBiquad lp, pk; bq_lp(&lp, 2800.0f, 0.7f, sr); bq_peak(&pk, 1200.0f, 1.2f, 5.0f, sr);
    float p[3] = {0, 0, 0};
    const float fr[3] = {233.1f, 236.0f, 349.2f};
    const float am[3] = {1.0f, 0.8f, 0.5f};
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float bend = t > 0.62f ? dsp_exp(-0.04f * (t - 0.62f) / 0.3f) : 1.0f;
        float vib = 1.0f + 0.003f * dsp_sin(5.5f * t);
        float e = (t < 0.01f ? t / 0.01f : 1.0f) * (t > 0.78f ? dsp_exp(-(t - 0.78f) / 0.05f) : 1.0f);
        float x = 0;
        for (int k = 0; k < 3; k++) {
            float dt = fr[k] * bend * vib / sr;
            p[k] += dt; if (p[k] >= 1) p[k] -= 1;
            x += am[k] * saw_blep(p[k], dt);
        }
        o[i] = bq_run(&pk, bq_run(&lp, x)) * e;
    }
    return n;
}

// one brass note: additive harmonics with a scoop and brightness bloom, then a release
static void add_brass(float* o, int n, float sr, float t0, float dur, float f, float amp) {
    static float tmp[48000];
    int i0 = (int)(t0 * sr), len = (int)((dur + 0.25f) * sr);
    if (len > 48000) len = 48000;
    if (len > n - i0) len = n - i0;
    if (len <= 0 || amp <= 0) return;
    DspPartial p[16];
    int np = 0;
    for (int k = 1; k <= 12; k++) {
        float fk = f * (float)k;
        if (fk > sr * 0.42f) break;
        float fm = (fk - 1350.0f) / 850.0f;
        p[np].ratio = (float)k; p[np].amp = powf((float)k, -0.8f) * (0.5f + 1.1f * dsp_exp(-fm * fm));
        p[np].decay = 0; p[np].attack = 0.007f + 0.0035f * (float)k;
        np++;
    }
    memset(tmp, 0, sizeof(float) * (size_t)len);
    dsp_additive(tmp, len, sr, f, p, np, (float)len / sr, -38.0f, 0.022f, sr * 0.45f);
    int nd = (int)(dur * sr);
    float rk = dsp_exp(-1.0f / (0.06f * sr)), rel = amp;
    for (int i = 0; i < len; i++) {
        if (i > nd) rel *= rk;
        o[i0 + i] += tmp[i] * rel;
    }
}

static int s_fanfare(float* o, float sr) {
    int n = (int)(1.6f * sr);
    // pickup triplet into a bright f6/9 hit, top voice resolving a 9th to the 3rd. the second take is
    // the same a tritone up, so no key is more than three semitones from one of them
    const float x = s_var ? 1.41421f : 1.0f;
    add_brass(o, n, sr, 0.000f, 0.06f, 523.25f * x, 0.5f);
    add_brass(o, n, sr, 0.085f, 0.06f, 587.33f * x, 0.5f);
    add_brass(o, n, sr, 0.170f, 0.06f, 659.26f * x, 0.55f);
    const float ch[5] = {174.61f, 349.23f, 440.0f, 587.33f, 783.99f};
    for (int k = 0; k < 5; k++) add_brass(o, n, sr, 0.26f, 0.85f, ch[k] * x, k == 0 ? 0.45f : 0.36f);
    add_brass(o, n, sr, 0.26f, 0.26f, 1174.66f * x, 0.42f);
    add_brass(o, n, sr, 0.56f, 0.55f, 880.0f * x, 0.42f);
    add_bell(o, n, sr, 0.26f, 1396.9f * x, 0.22f, 0.45f, 0.4f);
    add_bell(o, n, sr, 0.31f, 1760.0f * x, 0.2f, 0.45f, 0.4f);
    add_bell(o, n, sr, 0.36f, 2349.3f * x, 0.16f, 0.5f, 0.4f);
    add_chirp(o, n, sr, 0.26f, 0.6f, 87.3f * x, 82.0f * x, 0.55f, 0.002f, 0.22f, 0);
    add_noise(o, n, sr, 0.26f, 0.12f, 0.002f, 0.35f, 5500.0f, 0.7f, 1, SEED(66));
    dsp_room(o, n, sr, 1.0f, 0.16f);
    dsp_fade(o, n, 0, (int)(0.12f * sr));
    return n;
}

static int s_sparkle(float* o, float sr) {
    int n = (int)(0.9f * sr);
    const float scale[6] = {2093.0f, 2349.3f, 2637.0f, 3136.0f, 3520.0f, 4186.0f};
    uint32_t s = SEED(77);
    for (int k = 0; k < 10; k++) {
        int idx = (k * 6) / 10 + (int)(dsp_rand01(&s) * 1.99f);
        if (idx > 5) idx = 5;
        float t0 = 0.042f * (float)k + 0.01f * dsp_rand01(&s);
        add_bell(o, n, sr, t0, scale[idx], 0.5f - 0.025f * (float)k, 0.2f, 0.3f);
    }
    add_noise(o, n, sr, 0.0f, 0.05f, 0.15f, 0.2f, 7500.0f, 0.7f, 1, SEED(78));
    dsp_fade(o, n, 0, (int)(0.1f * sr));
    return n;
}

static int s_cheer(float* o, float sr) {
    int n = (int)(1.5f * sr);
    uint32_t s = SEED(0xc4ee);
    const float vf1[4] = {730, 530, 450, 350}, vf2[4] = {1200, 1800, 900, 900};
    for (int v = 0; v < 6; v++) {
        float st = 0.03f + 0.2f * dsp_rand01(&s);
        float du = 0.6f + 0.8f * dsp_rand01(&s);
        float f0 = 150.0f + 220.0f * dsp_rand01(&s);
        int vw = (int)(dsp_rand01(&s) * 3.99f);
        int woo = dsp_rand01(&s) < 0.3f;
        float sc = 0.95f + 0.2f * dsp_rand01(&s);
        VKey k[4] = {
            {0, f0, vf1[vw] * sc, vf2[vw] * sc, 2700 * sc, 0, 0.2f},
            {0.07f, f0 * (woo ? 1.15f : 1.05f), vf1[vw] * sc, vf2[vw] * sc, 2700 * sc, 1, 0.25f},
            {du * 0.6f, f0 * (woo ? 1.4f : 1.1f), vf1[vw] * sc * 0.95f, vf2[vw] * sc, 2700 * sc, 0.8f, 0.3f},
            {du, f0 * (woo ? 1.25f : 0.92f), vf1[vw] * sc * 0.9f, vf2[vw] * sc, 2700 * sc, 0, 0.1f},
        };
        int i0 = (int)(st * sr);
        vox(o + i0, n - i0, sr, k, 4, 25, 5.0f + 2 * dsp_rand01(&s), 0.07f, s, 0, 900.0f);
    }
    // the stadium: formant-shaped noise with slow random swells
    DspBiquad b1, b2, b3;
    bq_bp(&b1, 600.0f, 1.1f, sr); bq_bp(&b2, 1400.0f, 1.2f, sr); bq_bp(&b3, 2800.0f, 1.4f, sr);
    DspOnePole am; op_lp_set(&am, 6.0f, sr); am.z = 0;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float x = dsp_noise(&s);
        float sw = 0.8f + 0.45f * op_lp(&am, dsp_noise(&s) * 3.0f);
        float e = env_ar(t, 0.15f, 0.7f);
        o[i] += (bq_run(&b1, x) + 0.8f * bq_run(&b2, x) + 0.35f * bq_run(&b3, x)) * e * sw;
    }
    // two-finger whistles and scattered claps
    add_chirp(o, n, sr, 0.12f, 0.45f, 2100.0f, 2600.0f, 0.09f, 0.03f, 0.25f, 0);
    add_chirp(o, n, sr, 0.35f, 0.4f, 2500.0f, 2300.0f, 0.06f, 0.02f, 0.2f, 0);
    DspBiquad cb; bq_bp(&cb, 1400.0f, 1.0f, sr);
    for (int c = 0; c < 36; c++) {
        float t0 = 0.08f + 1.15f * dsp_rand01(&s) * dsp_rand01(&s);
        int i0 = (int)(t0 * sr);
        float a = 0.22f * (1.0f - t0 / 1.5f);
        bq_reset(&cb);
        for (int i = 0; i < (int)(0.025f * sr) && i0 + i < n; i++)
            o[i0 + i] += bq_run(&cb, dsp_noise(&s)) * a * dsp_exp(-(float)i / (0.006f * sr));
    }
    dsp_room(o, n, sr, 1.6f, 0.3f);
    dsp_fade(o, n, (int)(0.01f * sr), (int)(0.3f * sr));
    return n;
}

static int s_aww(float* o, float sr) {
    int n = (int)(1.25f * sr);
    uint32_t s = SEED(0xa11);
    for (int v = 0; v < 6; v++) {
        float st = 0.06f * dsp_rand01(&s);
        float f0 = 140.0f + 160.0f * dsp_rand01(&s);
        float sc = 0.95f + 0.2f * dsp_rand01(&s);
        float du = 1.0f + 0.15f * dsp_rand01(&s);
        VKey k[4] = {
            {0, f0 * 1.12f, 700 * sc, 1100 * sc, 2600 * sc, 0, 0.3f},
            {0.13f, f0 * 1.1f, 680 * sc, 1060 * sc, 2600 * sc, 1, 0.25f},
            {du * 0.7f, f0 * 0.88f, 560 * sc, 930 * sc, 2500 * sc, 0.75f, 0.2f},
            {du, f0 * 0.8f, 480 * sc, 860 * sc, 2450 * sc, 0, 0.1f},
        };
        int i0 = (int)(st * sr);
        vox(o + i0, n - i0, sr, k, 4, 18, 4.5f + 1.5f * dsp_rand01(&s), 0.09f, s, 0, 800.0f);
    }
    dsp_room(o, n, sr, 1.5f, 0.3f);
    dsp_fade(o, n, 0, (int)(0.15f * sr));
    return n;
}

// ---------------------------------------------------------------- action

static int s_pop(float* o, float sr) {
    int n = (int)(0.1f * sr);
    uint32_t s = SEED(91);
    float ph = 0;
    float top = 1150.0f * VARF(0.07f);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float f = top - 780.0f * dsp_exp(-t / 0.009f);
        ph += f / sr;
        if (ph >= 1) ph -= 1;
        o[i] = dsp_sin(ph) * env_ar(t, 0.0008f, 0.02f) * 0.8f + 0.5f * dsp_noise(&s) * dsp_exp(-t / 0.0005f);
    }
    add_noise(o, n, sr, 0.0f, 0.5f, 0.0003f, 0.003f, 2500.0f, 0.9f, 0, SEED(92));
    return n;
}

static int s_splat(float* o, float sr) {
    int n = (int)(0.4f * sr);
    uint32_t s = SEED(0x5b1a7);
    DspSvf sv = {0}, sq = {0};
    DspOnePole jit; op_lp_set(&jit, 60.0f, sr); jit.z = 0;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        if ((i & 15) == 0) {
            svf_set(&sv, 600.0f + 2600.0f * dsp_exp(-t / 0.025f), 0.8f, sr);
            svf_set(&sq, 330.0f + 1500.0f * dsp_exp(-t / 0.055f), 3.0f, sr);
        }
        float x = dsp_noise(&s);
        float imp = svf_run(&sv, x, NULL, NULL) * dsp_exp(-t / 0.03f) * 1.4f;
        float bp;
        svf_run(&sq, x, &bp, NULL);
        float wob = 0.6f + 0.8f * fabsf(op_lp(&jit, dsp_noise(&s) * 4.0f));
        float squelch = bp * sq.k * wob * env_ar(t, 0.005f, 0.08f) * 1.5f;
        float thud = dsp_sin(85.0f * t) * dsp_exp(-t / 0.035f) * 0.8f;
        o[i] = imp + squelch + thud;
    }
    for (int d = 0; d < 5; d++) {
        float t0 = 0.05f + 0.25f * dsp_rand01(&s);
        float f0 = 900.0f + 1200.0f * dsp_rand01(&s);
        add_chirp(o, n, sr, t0, 0.035f, f0, f0 * 1.6f, 0.12f * (1.0f - t0), 0.001f, 0.01f, 0);
    }
    dsp_fade(o, n, 0, (int)(0.05f * sr));
    return n;
}

static int s_throw(float* o, float sr) {
    int n = (int)(0.36f * sr);
    uint32_t s = SEED(0x7407);
    DspSvf sv = {0};
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        if ((i & 15) == 0) {
            float fc = t < 0.1f ? dsp_elerp(380.0f, 2200.0f, t / 0.1f) : dsp_elerp(2200.0f, 600.0f, dsp_clamp((t - 0.1f) / 0.26f, 0, 1));
            svf_set(&sv, fc, 1.5f, sr);
        }
        float bp;
        svf_run(&sv, dsp_noise(&s), &bp, NULL);
        float e = t < 0.1f ? powf(t / 0.1f, 1.6f) : dsp_exp(-(t - 0.1f) / 0.075f);
        o[i] = bp * sv.k * e;
    }
    dsp_fade(o, n, 0, (int)(0.03f * sr));
    return n;
}

static int s_hit(float* o, float sr) {
    int n = (int)(0.28f * sr);
    uint32_t s = SEED(0x417);
    DspBiquad bp; bq_bp(&bp, 340.0f * VARF(0.1f), 1.2f, sr);
    float ph = 0;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float f = 58.0f * VARF(0.06f) + 100.0f * dsp_exp(-t / 0.02f);
        ph += f / sr;
        if (ph >= 1) ph -= 1;
        float body = dsp_sin(ph) * dsp_exp(-t / 0.1f);
        body = tanhf(2.0f * body) / tanhf(2.0f);
        o[i] = body * 0.8f + bq_run(&bp, dsp_noise(&s)) * dsp_exp(-t / 0.03f) * 2.8f;
    }
    // crisp "thwack" on top
    add_noise(o, n, sr, 0.0f, 1.5f, 0.0003f, 0.006f, 2600.0f * VARF(0.08f), 1.1f, 0, SEED(0x418));
    return n;
}

static int s_boing(float* o, float sr) {
    int n = (int)(0.42f * sr);
    DspSvf sv = {0};
    float ph = 0;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float wob = dsp_sin((14.0f * VARF(0.22f) + 8.0f * t) * t) * dsp_exp(-t / 0.15f);
        if ((i & 15) == 0) svf_set(&sv, 1200.0f + 500.0f * wob, 4.5f, sr);
        float f = 190.0f * VARF(-0.11f) * (1.0f + 0.035f * wob);
        float dt = f / sr;
        ph += dt;
        if (ph >= 1) ph -= 1;
        float bp;
        float x = saw_blep(ph, dt);
        float lp = svf_run(&sv, x, &bp, NULL);
        o[i] = (bp * sv.k + lp * 0.3f) * env_ar(t, 0.0015f, 0.12f);
    }
    dsp_fade(o, n, 0, (int)(0.04f * sr));
    return n;
}

static int s_splash(float* o, float sr) {
    int n = (int)(0.85f * sr);
    uint32_t s = SEED(0x5a5);
    DspBiquad lp6, hp2, lp9;
    bq_lp(&lp6, 6000.0f, 0.7f, sr); bq_hp(&hp2, 2200.0f, 0.7f, sr); bq_lp(&lp9, 900.0f, 0.7f, sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float x = dsp_noise(&s);
        o[i] = bq_run(&lp6, x) * dsp_exp(-t / 0.04f) * 1.1f
             + bq_run(&hp2, x) * env_ar(t, 0.01f, 0.2f) * 0.5f
             + bq_run(&lp9, x) * env_ar(t, 0.004f, 0.13f) * 1.2f;
    }
    for (int b = 0; b < 11; b++) {
        float t0 = 0.04f + 0.75f * dsp_rand01(&s) * dsp_rand01(&s);
        float f0 = 380.0f + 800.0f * dsp_rand01(&s);
        float du = 0.03f + 0.03f * dsp_rand01(&s);
        add_chirp(o, n, sr, t0, du, f0, f0 * 2.0f, 0.2f * (1.0f - t0), 0.002f, du * 0.5f, 0);
    }
    dsp_fade(o, n, 0, (int)(0.12f * sr));
    return n;
}

static int s_dash(float* o, float sr) {
    int n = (int)(0.24f * sr);
    uint32_t s = SEED(0xd45);
    DspSvf sv = {0};
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        if ((i & 15) == 0) svf_set(&sv, dsp_elerp(400.0f, 3400.0f, dsp_clamp(t / 0.12f, 0, 1)), 0.9f, sr);
        float hp;
        svf_run(&sv, dsp_noise(&s), NULL, &hp);
        o[i] = hp * env_ar(t, 0.004f, 0.05f) * 0.85f;
    }
    add_chirp(o, n, sr, 0.0f, 0.08f, 600.0f, 1700.0f, 0.22f, 0.002f, 0.035f, 0);
    add_chirp(o, n, sr, 0.0f, 0.06f, 110.0f, 70.0f, 0.4f, 0.001f, 0.02f, 0);
    return n;
}

static int s_bump(float* o, float sr) {
    int n = (int)(0.26f * sr);
    uint32_t s = SEED(0xb0b);
    float ph = 0;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float f = (150.0f * VARF(0.05f) + 80.0f * dsp_exp(-t / 0.035f)) * (1.0f + 0.04f * dsp_sin(20.0f * t) * dsp_exp(-t / 0.06f));
        ph += f / sr;
        if (ph >= 1) ph -= 1;
        o[i] = (dsp_sin(ph) + 0.25f * dsp_sin(ph * 2.0f)) * env_ar(t, 0.0015f, 0.075f);
    }
    // the short rubbery squeak of two tubes rubbing
    DspBiquad bp; bq_bp(&bp, 1500.0f * VARF(0.06f), 3.0f, sr);
    for (int i = 0; i < (int)(0.06f * sr); i++) {
        float t = (float)i / sr;
        o[i] += bq_run(&bp, dsp_noise(&s)) * (0.5f + 0.5f * dsp_sin(70.0f * t)) * env_ar(t, 0.006f, 0.015f) * 0.5f;
    }
    return n;
}

static int s_coin(float* o, float sr) {
    int n = (int)(0.48f * sr);
    // a shell tapped twice: a click, then an open fifth that rings
    add_noise(o, n, sr, 0.0f, 0.5f, 0.0004f, 0.004f, 3600.0f, 1.4f, 1, SEED(0x2c));
    add_bell(o, n, sr, 0.0f, 1760.0f, 0.55f, 0.07f, 0.5f);
    add_bell(o, n, sr, 0.04f, 2637.0f, 1.0f, 0.22f, 0.45f);
    add_bell(o, n, sr, 0.04f, 2642.0f, 0.3f, 0.18f, 0.0f);
    dsp_fade(o, n, 0, (int)(0.06f * sr));
    return n;
}

static int s_combo(float* o, float sr) {
    int n = (int)(0.7f * sr);
    const float f[4] = {1318.5f, 1568.0f, 1975.5f, 2637.0f};
    for (int k = 0; k < 4; k++) add_bell(o, n, sr, 0.042f * (float)k, f[k], 0.55f + 0.12f * (float)k, 0.26f, 0.45f);
    add_bell(o, n, sr, 0.19f, 5274.0f, 0.08f, 0.16f, 0.2f);
    dsp_fade(o, n, 0, (int)(0.08f * sr));
    return n;
}

static int s_ring(float* o, float sr) {
    int n = (int)(0.95f * sr);
    const float base[2] = {1318.5f, 1975.5f};
    const float r[4] = {1.0f, 2.405f, 4.0f, 5.85f};
    const float a[4] = {1.0f, 0.32f, 0.16f, 0.07f};
    const float d[4] = {0.42f, 0.2f, 0.11f, 0.05f};
    for (int b = 0; b < 2; b++) {
        for (int det = 0; det < 2; det++) {
            for (int k = 0; k < 4; k++) {
                float f = base[b] * r[k] * (det ? 1.0018f : 1.0f);
                if (f > sr * 0.45f) continue;
                float e = a[k] * (b ? 0.7f : 1.0f) * (det ? 0.6f : 1.0f), dk = dsp_exp(-1.0f / (d[k] * sr));
                double w = 6.283185307179586 * f / sr;
                float c = (float)cos(w), sn = (float)sin(w), re = 1.0f, im = 0;
                int i0 = (int)(0.025f * sr * (float)b);
                for (int i = i0; i < n; i++) {
                    float att = (i - i0) < 48 ? (float)(i - i0) / 48.0f : 1.0f;
                    o[i] += e * att * im * 0.5f;
                    float nre = re * c - im * sn;
                    im = re * sn + im * c;
                    re = nre;
                    e *= dk;
                }
            }
        }
    }
    uint32_t s = SEED(0x419);
    DspSvf sv = {0};
    for (int i = 0; i < (int)(0.2f * sr); i++) {
        float t = (float)i / sr;
        if ((i & 15) == 0) svf_set(&sv, dsp_elerp(2000.0f, 9000.0f, t / 0.2f), 1.2f, sr);
        float bp;
        svf_run(&sv, dsp_noise(&s), &bp, NULL);
        o[i] += bp * sv.k * env_ar(t, 0.05f, 0.05f) * 0.22f;
    }
    dsp_fade(o, n, 0, (int)(0.12f * sr));
    return n;
}

static int s_boost(float* o, float sr) {
    int n = (int)(0.62f * sr);
    uint32_t s = SEED(0xb005);
    DspSvf lp = {0}, nz = {0};
    float ph = 0;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float u = dsp_clamp(t / 0.42f, 0, 1);
        if ((i & 15) == 0) {
            svf_set(&lp, dsp_elerp(300.0f, 4500.0f, u), 3.0f, sr);
            svf_set(&nz, dsp_elerp(800.0f, 5000.0f, u), 0.8f, sr);
        }
        float f = dsp_elerp(110.0f, 440.0f, u), dt = f / sr;
        ph += dt;
        if (ph >= 1) ph -= 1;
        float e = (t < 0.025f ? t / 0.025f : 1.0f) * (t > 0.42f ? dsp_exp(-(t - 0.42f) / 0.05f) : 1.0f);
        float x = svf_run(&lp, saw_blep(ph, dt), NULL, NULL);
        float hp;
        svf_run(&nz, dsp_noise(&s), NULL, &hp);
        o[i] = (x * 0.65f + hp * 0.35f) * e + dsp_sin(60.0f * t) * dsp_exp(-t / 0.08f) * 0.55f;
    }
    return n;
}

static int s_fall(float* o, float sr) {
    int n = (int)(0.95f * sr);
    uint32_t s = SEED(0xfa11);
    DspSvf br = {0};
    float ph = 0;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float u = dsp_clamp(t / 0.85f, 0, 1);
        float f = 1700.0f * dsp_exp(-1.7346f * u * (1.15f - 0.15f * u)) * (1.0f + 0.012f * dsp_sinp(5.5f * t - (float)(int)(5.5f * t)));
        ph += f / sr;
        if (ph >= 1) ph -= 1;
        if ((i & 31) == 0) svf_set(&br, f, 4.0f, sr);
        float bp;
        svf_run(&br, dsp_noise(&s), &bp, NULL);
        float e = (t < 0.02f ? t / 0.02f : 1.0f) * (t > 0.85f ? dsp_exp(-(t - 0.85f) / 0.025f) : 1.0f) * (1.0f - 0.35f * u);
        o[i] = e * (dsp_sin(ph) + 0.06f * dsp_sin(ph * 2.0f) + 0.25f * bp * br.k);
    }
    return n;
}

static int s_step(float* o, float sr) {
    int n = (int)(0.08f * sr);
    uint32_t s = SEED(0x57e9);
    DspBiquad lp; bq_lp(&lp, 1100.0f * VARF(0.18f), 0.7f, sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float x = dsp_noise(&s);
        o[i] = bq_run(&lp, x) * env_ar(t, 0.002f, 0.012f) * 1.2f + dsp_sin(90.0f * VARF(-0.07f) * t) * env_ar(t, 0.002f, 0.015f) * 0.7f
             + x * dsp_exp(-t / 0.0022f) * 0.1f;
    }
    return n;
}

static int s_jump(float* o, float sr) {
    int n = (int)(0.2f * sr);
    uint32_t s = SEED(0x1a3b);
    DspSvf sv = {0};
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        if ((i & 15) == 0) svf_set(&sv, dsp_elerp(500.0f, 2400.0f * VARF(0.06f), dsp_clamp(t / 0.12f, 0, 1)), 1.2f, sr);
        float bp;
        svf_run(&sv, dsp_noise(&s), &bp, NULL);
        o[i] = bp * sv.k * env_ar(t, 0.02f, 0.05f) * 0.7f;
    }
    add_chirp(o, n, sr, 0.0f, 0.12f, 300.0f, 620.0f * VARF(0.05f), 0.35f, 0.004f, 0.04f, 0);
    return n;
}

static int s_land(float* o, float sr) {
    int n = (int)(0.18f * sr);
    uint32_t s = SEED(0x1a2d);
    DspBiquad lp, bp; bq_lp(&lp, 900.0f * VARF(0.15f), 0.7f, sr); bq_bp(&bp, 3000.0f, 1.0f, sr);
    float ph = 0;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        ph += (60.0f + 50.0f * dsp_exp(-t / 0.03f)) / sr;
        if (ph >= 1) ph -= 1;
        float x = dsp_noise(&s);
        o[i] = dsp_sin(ph) * env_ar(t, 0.002f, 0.035f) + bq_run(&lp, x) * env_ar(t, 0.002f, 0.025f) * 0.9f
             + bq_run(&bp, x) * env_ar(t, 0.01f, 0.04f) * 0.15f;
    }
    return n;
}

static int s_break(float* o, float sr) {
    int n = (int)(0.48f * sr);
    uint32_t s = SEED(0xb4ea);
    const float mf[4] = {380.0f, 820.0f, 1450.0f, 2300.0f};
    const float mq[4] = {6.0f, 8.0f, 9.0f, 10.0f};
    DspBiquad m[4], hp;
    for (int k = 0; k < 4; k++) bq_bp(&m[k], mf[k], mq[k], sr);
    bq_hp(&hp, 2500.0f, 0.7f, sr);
    float* ex = o;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        ex[i] = dsp_noise(&s) * dsp_exp(-t / 0.002f);
    }
    for (int c = 0; c < 6; c++) {
        float t0 = 0.015f + 0.15f * dsp_rand01(&s);
        int i0 = (int)(t0 * sr);
        float a = 0.6f * (1.0f - t0 * 3.0f);
        for (int i = 0; i < (int)(0.004f * sr) && i0 + i < n; i++) ex[i0 + i] += dsp_noise(&s) * a * dsp_exp(-(float)i / (0.001f * sr));
    }
    for (int c = 0; c < 14; c++) {
        float t0 = 0.08f + 0.33f * dsp_rand01(&s);
        int i0 = (int)(t0 * sr);
        float a = 0.18f * (1.0f - t0);
        for (int i = 0; i < 20 && i0 + i < n; i++) ex[i0 + i] += dsp_noise(&s) * a;
    }
    for (int i = 0; i < n; i++) {
        float x = ex[i];
        float y = bq_run(&m[0], x) * 1.0f + bq_run(&m[1], x) * 0.8f + bq_run(&m[2], x) * 0.6f + bq_run(&m[3], x) * 0.4f;
        o[i] = y * 2.5f + bq_run(&hp, x) * 0.5f;
    }
    dsp_fade(o, n, 0, (int)(0.08f * sr));
    return n;
}

// loopable: every modulation completes whole cycles over the loop, then a crossfaded tail hides the noise seam
static int s_wind(float* o, float sr) {
    const float L = 1.2f;
    int n = (int)(L * sr), x = (int)(0.3f * sr);
    uint32_t s = SEED(0x3141);
    DspSvf sv = {0};
    DspBiquad hp; bq_hp(&hp, 3200.0f, 0.7f, sr);
    static float tail[16000];
    if (x > 16000) x = 16000;
    for (int i = 0; i < n + x; i++) {
        float t = (float)i / sr;
        float m1 = dsp_sin(t / L), m2 = dsp_sin(3.0f * t / L + 0.3f), m3 = dsp_sin(2.0f * t / L + 0.7f);
        if ((i & 15) == 0) svf_set(&sv, 650.0f + 260.0f * m1 + 90.0f * m2, 0.75f, sr);
        float nz = dsp_noise(&s), bp;
        svf_run(&sv, nz, &bp, NULL);
        float y = bp * sv.k * (0.85f + 0.15f * m2) + bq_run(&hp, nz) * 0.10f * (0.7f + 0.3f * m3);
        if (i < n) o[i] = y; else tail[i - n] = y;
    }
    for (int i = 0; i < x; i++) {
        float u = (float)i / (float)x;
        float a = sinf(u * DSP_PI * 0.5f), b = cosf(u * DSP_PI * 0.5f);
        o[i] = o[i] * a + tail[i] * b;
    }
    return n;
}

// ---------------------------------------------------------------- peb voices: short natural blips

// "hey!": aspirated onset into a bright, rising-then-settling /ei/
static int s_v_yay(float* o, float sr) {
    int n = (int)(0.4f * sr);
    const VKey k[] = {
        {0.000f, 240, 560, 1800, 2600, 0.00f, 0.30f},
        {0.050f, 250, 560, 1820, 2600, 0.05f, 0.28f},
        {0.075f, 268, 540, 1850, 2620, 0.95f, 0.04f},
        {0.170f, 300, 470, 2000, 2700, 1.00f, 0.03f},
        {0.300f, 272, 390, 2180, 2800, 0.70f, 0.04f},
        {0.400f, 258, 370, 2220, 2850, 0.00f, 0.02f},
    };
    // the other take is a "woo"
    const VKey w[] = {
        {0.000f, 255, 330, 760, 2300, 0.00f, 0.25f},
        {0.050f, 262, 330, 760, 2300, 0.80f, 0.06f},
        {0.150f, 318, 350, 820, 2350, 1.00f, 0.03f},
        {0.280f, 342, 350, 860, 2350, 0.80f, 0.04f},
        {0.390f, 296, 330, 800, 2300, 0.00f, 0.02f},
    };
    if (s_var) vox(o, n, sr, w, 5, 14, 5.5f, 0.2f, 0x3b7, 0, 950.0f);
    else vox(o, n, sr, k, 6, 12, 5.5f, 0.55f, 0x7a7, 0, 950.0f);
    return n;
}

// "oof": breathy push, falling pitch, closing into a soft /f/
static int s_v_oof(float* o, float sr) {
    int n = (int)(0.3f * sr);
    const VKey k[] = {
        {0.00f, 215, 420, 1000, 2400, 0.00f, 0.40f},
        {0.02f, 212, 430, 1020, 2400, 0.95f, 0.10f},
        {0.10f, 185, 440, 1000, 2400, 0.85f, 0.08f},
        {0.17f, 160, 410, 950, 2350, 0.40f, 0.10f},
        {0.21f, 150, 400, 940, 2350, 0.00f, 0.00f},
    };
    // and an "ow"
    const VKey w[] = {
        {0.00f, 236, 700, 1250, 2500, 0.00f, 0.30f},
        {0.02f, 240, 720, 1240, 2500, 0.95f, 0.08f},
        {0.11f, 214, 620, 1060, 2450, 0.85f, 0.06f},
        {0.20f, 176, 460, 880, 2400, 0.45f, 0.08f},
        {0.26f, 160, 420, 850, 2400, 0.00f, 0.00f},
    };
    if (s_var) { vox(o, n, sr, w, 5, 0, 0, 0.67f, 0x21d, 0, 800.0f); return n; }
    vox(o, n, sr, k, 5, 0, 0, 0.55f, 0x00f, 0, 800.0f);
    add_noise(o, n, sr, 0.18f, 0.08f, 0.015f, 0.025f, 3000.0f, 0.7f, 1, 0xf00);
    return n;
}

// "huh?": breath onset, neutral vowel, question rise
static int s_v_huh(float* o, float sr) {
    int n = (int)(0.34f * sr);
    const VKey k[] = {
        {0.00f, 190, 640, 1190, 2390, 0.00f, 0.45f},
        {0.05f, 192, 640, 1190, 2390, 0.85f, 0.10f},
        {0.18f, 225, 650, 1200, 2400, 0.90f, 0.04f},
        {0.29f, 285, 640, 1220, 2420, 0.60f, 0.04f},
        {0.34f, 300, 630, 1230, 2420, 0.00f, 0.00f},
    };
    vox(o, n, sr, k, 5, 0, 0, 0.55f, 0x40b, 0, 900.0f);
    return n;
}

// "hmm": closed-mouth nasal hum with a thoughtful dip
static int s_v_hmm(float* o, float sr) {
    int n = (int)(0.55f * sr);
    const VKey k[] = {
        {0.00f, 212, 280, 1300, 2300, 0.00f, 0.03f},
        {0.07f, 210, 280, 1300, 2300, 0.90f, 0.02f},
        {0.28f, 190, 270, 1250, 2300, 1.00f, 0.02f},
        {0.46f, 208, 275, 1280, 2300, 0.80f, 0.02f},
        {0.55f, 214, 280, 1300, 2300, 0.00f, 0.00f},
    };
    vox(o, n, sr, k, 5, 14, 4.0f, 0.65f, 0x4aa, 1.0f, 600.0f);
    DspBiquad notch, lp;
    bq_peak(&notch, 1000.0f, 2.0f, -14.0f, sr);
    bq_lp(&lp, 1500.0f, 0.7f, sr);
    for (int i = 0; i < n; i++) o[i] = bq_run(&lp, bq_run(&notch, o[i]));
    return n;
}

// ---------------------------------------------------------------- pass 2: texture, footsteps, world

static float s_ex[48000];

// excitation through a bank of resonant modes (wood, stone, hulls, rigging)
static void resonate(float* o, const float* ex, int n, float sr, const float* f, const float* q, const float* g, int nm) {
    for (int m = 0; m < nm; m++) {
        if (f[m] >= sr * 0.45f) continue;
        DspBiquad b;
        bq_bp(&b, f[m], q[m], sr);
        for (int i = 0; i < n; i++) o[i] += bq_run(&b, ex[i]) * g[m];
    }
}

// sparse short noise grains in a band: sand crunch, leaf rustle, fizz
static void add_grains(float* o, int n, float sr, float t0, float t1, int count, float flo, float fhi,
                       float amp, float decay, uint32_t seed) {
    uint32_t s = seed;
    DspBiquad b;
    for (int k = 0; k < count; k++) {
        float tt = t0 + (t1 - t0) * dsp_rand01(&s);
        float u = (tt - t0) / (t1 - t0 + 1e-6f);
        float a = amp * (0.35f + 0.65f * dsp_rand01(&s)) * (1.0f - 0.6f * u);
        bq_bp(&b, flo + (fhi - flo) * dsp_rand01(&s), 1.4f, sr);
        int i0 = (int)(tt * sr), len = (int)(decay * 6.0f * sr);
        float e = a, kk = dsp_exp(-1.0f / (decay * sr));
        for (int i = 0; i < len && i0 + i < n; i++) { o[i0 + i] += bq_run(&b, dsp_noise(&s)) * e; e *= kk; }
    }
}

static int s_ui_whoosh(float* o, float sr) {
    int n = (int)(0.42f * sr);
    uint32_t s = SEED(0x3001);
    DspSvf sv = {0};
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        if ((i & 15) == 0) {
            float fc = t < 0.16f ? dsp_elerp(500.0f, 3600.0f, t / 0.16f) : dsp_elerp(3600.0f, 1400.0f, dsp_clamp((t - 0.16f) / 0.26f, 0, 1));
            svf_set(&sv, fc, 1.1f, sr);
        }
        float bp;
        svf_run(&sv, dsp_noise(&s), &bp, NULL);
        float e = t < 0.13f ? (t / 0.13f) * (t / 0.13f) : dsp_exp(-(t - 0.13f) / 0.085f);
        o[i] = bp * sv.k * e;
    }
    add_chirp(o, n, sr, 0.02f, 0.3f, 900.0f, 1700.0f, 0.05f, 0.1f, 0.08f, 0);
    dsp_fade(o, n, 0, (int)(0.04f * sr));
    return n;
}

static int s_ui_slide(float* o, float sr) {
    int n = (int)(0.025f * sr);
    uint32_t s = SEED(0x3002);
    float f = 4200.0f * VARF(-0.04f);
    float p1 = 0, p2 = 0, e1 = 0.7f, e2 = 0.3f, k1 = dsp_exp(-1.0f / (0.0025f * sr)), k2 = dsp_exp(-1.0f / (0.004f * sr));
    for (int i = 0; i < n; i++) {
        o[i] = dsp_sinp(p1) * e1 + dsp_sinp(p2) * e2 + 0.08f * dsp_noise(&s) * (i < 12 ? 1.0f : 0.0f);
        p1 += f / sr; p2 += f * 0.5f / sr;
        if (p1 >= 1) p1 -= 1;
        if (p2 >= 1) p2 -= 1;
        e1 *= k1; e2 *= k2;
    }
    dsp_fade(o, n, 2, 40);
    return n;
}

static int s_ui_carousel(float* o, float sr) {
    int n = (int)(0.09f * sr);
    uint32_t s = SEED(0x3003);
    float t = -1.0f / sr;
    float k = VARF(0.05f);
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        o[i] = dsp_sin(1350.0f * k * t) * dsp_exp(-t / 0.012f) * 0.7f + dsp_sin(620.0f * k * t) * dsp_exp(-t / 0.018f) * 0.5f;
    }
    add_noise(o, n, sr, 0.0f, 0.4f, 0.0003f, 0.0018f, 3000.0f, 1.0f, 0, SEED(0x3004));
    add_noise(o, n, sr, 0.0f, 0.05f, 0.012f, 0.02f, 5000.0f, 0.7f, 1, SEED(0x3005));
    (void)s;
    return n;
}

static int s_ui_type(float* o, float sr) {
    int n = (int)(0.05f * sr);
    float k = VARF(0.06f);
    add_noise(o, n, sr, 0.0f, 0.9f, 0.0002f, 0.0012f, 4500.0f * k, 1.2f, 0, SEED(0x3006));
    add_chirp(o, n, sr, 0.0f, 0.03f, 2200.0f * k, 2150.0f * k, 0.25f, 0.0005f, 0.004f, 0);
    add_chirp(o, n, sr, 0.012f, 0.035f, 900.0f * k, 860.0f * k, 0.35f, 0.0008f, 0.007f, 0);
    add_noise(o, n, sr, 0.012f, 0.3f, 0.0003f, 0.0015f, 2500.0f * k, 1.0f, 0, SEED(0x3007));
    return n;
}

static int s_ui_toast(float* o, float sr) {
    int n = (int)(0.42f * sr);
    add_chirp(o, n, sr, 0.0f, 0.04f, 500.0f, 1150.0f, 0.4f, 0.002f, 0.012f, 0);
    add_bell(o, n, sr, 0.035f, 1568.0f, 0.55f, 0.18f, 0.35f);
    add_bell(o, n, sr, 0.095f, 2093.0f, 0.7f, 0.24f, 0.35f);
    dsp_fade(o, n, 0, (int)(0.05f * sr));
    return n;
}

static int s_ui_confirm(float* o, float sr) {
    int n = (int)(0.62f * sr);
    // a low punch, a bright major stab and a quick rising sparkle: decisive, never shrill
    add_chirp(o, n, sr, 0.0f, 0.12f, 130.0f, 70.0f, 0.8f, 0.001f, 0.04f, 0);
    add_noise(o, n, sr, 0.0f, 0.5f, 0.0003f, 0.002f, 3000.0f, 0.9f, 0, SEED(0x3008));
    const float ch[4] = {1046.5f, 1318.5f, 1568.0f, 2093.0f};
    for (int k = 0; k < 4; k++) add_bell(o, n, sr, 0.005f * (float)k, ch[k], k == 3 ? 0.4f : 0.55f, 0.3f, 0.4f);
    DspSvf sv = {0};
    uint32_t s = SEED(0x3009);
    float t = -1.0f / sr;
    for (int i = 0; i < (int)(0.2f * sr); i++) {
        t += 1.0f / sr;
        if ((i & 15) == 0) svf_set(&sv, dsp_elerp(2000.0f, 8000.0f, t / 0.2f), 1.2f, sr);
        float bp;
        svf_run(&sv, dsp_noise(&s), &bp, NULL);
        o[i] += bp * sv.k * env_ar(t, 0.05f, 0.06f) * 0.14f;
    }
    dsp_fade(o, n, 0, (int)(0.08f * sr));
    return n;
}

// ---- footsteps: heel contact + surface character

static int s_foot_sand(float* o, float sr) {
    int n = (int)(0.22f * sr);
    uint32_t s = SEED(0x4001);
    DspBiquad lp; bq_lp(&lp, 220.0f, 0.7f, sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        o[i] = bq_run(&lp, dsp_noise(&s)) * env_ar(t, 0.004f, 0.03f) * 1.6f + dsp_sin(70.0f * t) * env_ar(t, 0.003f, 0.025f) * 0.4f;
    }
    // the crunch: dozens of tiny grains compacting under the foot
    add_grains(o, n, sr, 0.004f, 0.13f, 34, 1800.0f * VARF(0.08f), 4200.0f, 0.5f, 0.003f, SEED(0x4002));
    add_noise(o, n, sr, 0.0f, 0.12f, 0.02f, 0.05f, 3000.0f, 0.6f, 0, SEED(0x4003));
    dsp_fade(o, n, 0, (int)(0.03f * sr));
    return n;
}

static int s_foot_wood(float* o, float sr) {
    int n = (int)(0.24f * sr);
    uint32_t s = SEED(0x4004);
    memset(s_ex, 0, sizeof(float) * (size_t)n);
    DspOnePole lp; op_lp_set(&lp, 2600.0f, sr); lp.z = 0;
    int ni = (int)(0.0018f * sr);
    for (int i = 0; i < ni; i++) s_ex[i] = op_lp(&lp, dsp_noise(&s)) * (1.0f - (float)i / (float)ni);
    float k = VARF(0.05f);
    // hollow boards: a low body plus a couple of plank modes
    const float f[4] = {165.0f * k, 410.0f * k, 890.0f * k, 1700.0f * k};
    const float q[4] = {7.0f, 9.0f, 11.0f, 9.0f};
    const float g[4] = {2.2f, 1.5f, 0.9f, 0.4f};
    resonate(o, s_ex, n, sr, f, q, g, 4);
    for (int i = 0; i < ni; i++) o[i] += s_ex[i] * 0.4f;
    if (s_var == 2) add_noise(o, n, sr, 0.03f, 0.05f, 0.03f, 0.04f, 620.0f, 6.0f, 0, SEED(0x4005));
    dsp_fade(o, n, 0, (int)(0.03f * sr));
    return n;
}

static int s_foot_stone(float* o, float sr) {
    int n = (int)(0.15f * sr);
    float k = VARF(0.06f);
    add_noise(o, n, sr, 0.0f, 1.0f, 0.0002f, 0.0015f, 3200.0f * k, 0.8f, 1, SEED(0x4006));
    add_chirp(o, n, sr, 0.0f, 0.05f, 2400.0f * k, 2380.0f * k, 0.25f, 0.0003f, 0.007f, 0);
    add_chirp(o, n, sr, 0.0f, 0.04f, 3650.0f * k, 3600.0f * k, 0.15f, 0.0003f, 0.005f, 0);
    add_chirp(o, n, sr, 0.0f, 0.08f, 120.0f, 95.0f, 0.5f, 0.001f, 0.015f, 0);
    add_noise(o, n, sr, 0.008f, 0.12f, 0.004f, 0.02f, 5200.0f, 0.8f, 0, SEED(0x4007));
    return n;
}

static int s_foot_grass(float* o, float sr) {
    int n = (int)(0.22f * sr);
    uint32_t s = SEED(0x4008);
    DspBiquad bp, lp;
    bq_bp(&bp, 3600.0f * VARF(0.07f), 0.8f, sr);
    bq_lp(&lp, 180.0f, 0.7f, sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float x = dsp_noise(&s);
        // blades brush first, the soft heel lands under them
        o[i] = bq_run(&bp, x) * env_ar(t, 0.025f, 0.06f) * 0.7f + bq_run(&lp, x) * env_ar(t, 0.01f, 0.03f) * 1.2f;
    }
    add_grains(o, n, sr, 0.02f, 0.12f, 10, 2500.0f, 5500.0f, 0.15f, 0.004f, SEED(0x4009));
    dsp_fade(o, n, 0, (int)(0.04f * sr));
    return n;
}

static int s_foot_water(float* o, float sr) {
    int n = (int)(0.28f * sr);
    uint32_t s = SEED(0x400a);
    DspBiquad lp5, bps;
    bq_lp(&lp5, 5000.0f, 0.7f, sr);
    bq_bp(&bps, 900.0f * VARF(0.1f), 1.1f, sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float x = dsp_noise(&s);
        o[i] = bq_run(&lp5, x) * env_ar(t, 0.002f, 0.03f) * 0.9f + bq_run(&bps, x) * env_ar(t, 0.01f, 0.09f) * 1.4f;
    }
    add_chirp(o, n, sr, 0.0f, 0.08f, 160.0f, 120.0f, 0.45f, 0.002f, 0.025f, 0);
    for (int b = 0; b < 4; b++) {
        float t0 = 0.03f + 0.18f * dsp_rand01(&s);
        float f0 = 420.0f + 600.0f * dsp_rand01(&s);
        add_chirp(o, n, sr, t0, 0.035f, f0, f0 * 1.8f, 0.14f, 0.002f, 0.015f, 0);
    }
    dsp_fade(o, n, 0, (int)(0.06f * sr));
    return n;
}

// ---- world one-shots

static int s_gull(float* o, float sr) {
    int n = (int)(0.95f * sr);
    uint32_t s = SEED(0x5001);
    int calls = 2 + (int)(dsp_rand01(&s) * 1.99f);
    DspBiquad b1, b2, lp;
    bq_bp(&b1, 2400.0f, 2.0f, sr);
    bq_bp(&b2, 3900.0f, 2.5f, sr);
    bq_lp(&lp, 6000.0f, 0.7f, sr);
    float t0 = 0.0f;
    for (int c = 0; c < calls; c++) {
        float du = 0.17f + 0.08f * dsp_rand01(&s);
        float fbase = (1050.0f + 250.0f * dsp_rand01(&s)) * VARF(0.08f);
        int i0 = (int)(t0 * sr), len = (int)(du * sr);
        float ph = 0, t = 0;
        for (int i = 0; i < len && i0 + i < n; i++, t += 1.0f / sr) {
            float u = t / du;
            // "kee-ow": a fast rise, a held cry, a falling tail
            float f = u < 0.15f ? fbase * (1.0f + 0.75f * (u / 0.15f)) : u < 0.6f ? fbase * 1.75f : fbase * (1.75f - 0.6f * (u - 0.6f) / 0.4f);
            float dt = f / sr;
            ph += dt;
            if (ph >= 1) ph -= 1;
            float rasp = 1.0f + 0.35f * dsp_noise(&s);
            float e = (u < 0.08f ? u / 0.08f : 1.0f) * (u > 0.7f ? (1.0f - u) / 0.3f : 1.0f);
            float x = saw_blep(ph, dt) * rasp * e;
            o[i0 + i] += bq_run(&lp, bq_run(&b1, x) * 1.2f + bq_run(&b2, x) * 0.6f + x * 0.15f);
        }
        t0 += du + 0.06f + 0.1f * dsp_rand01(&s);
    }
    dsp_room(o, n, sr, 1.8f, 0.35f);
    dsp_fade(o, n, 0, (int)(0.08f * sr));
    return n;
}

static int s_wave_lap(float* o, float sr) {
    int n = (int)(0.75f * sr);
    uint32_t s = SEED(0x5002);
    DspBiquad lp, bp;
    bq_lp(&lp, 2400.0f, 0.7f, sr);
    bq_bp(&bp, 1300.0f * VARF(0.12f), 0.9f, sr);
    DspOnePole fl; op_lp_set(&fl, 18.0f, sr); fl.z = 0;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float x = dsp_noise(&s);
        float flutter = 0.55f + 0.9f * fabsf(op_lp(&fl, dsp_noise(&s) * 4.0f));
        o[i] = bq_run(&lp, x) * env_ar(t, 0.004f, 0.03f) * 1.1f + bq_run(&bp, x) * env_ar(t, 0.03f, 0.3f) * flutter * 0.9f;
    }
    add_chirp(o, n, sr, 0.0f, 0.18f, 300.0f * VARF(0.1f), 140.0f, 0.6f, 0.003f, 0.06f, 0);
    for (int b = 0; b < 3; b++) {
        float t0 = 0.12f + 0.4f * dsp_rand01(&s);
        float f0 = 700.0f + 900.0f * dsp_rand01(&s);
        add_chirp(o, n, sr, t0, 0.03f, f0, f0 * 1.7f, 0.08f, 0.002f, 0.012f, 0);
    }
    dsp_fade(o, n, 0, (int)(0.15f * sr));
    return n;
}

static int s_foghorn(float* o, float sr) {
    int n = (int)(2.6f * sr);
    uint32_t s = SEED(0x5003);
    DspBiquad f1, lp;
    bq_peak(&f1, 420.0f, 1.5f, 8.0f, sr);
    bq_lp(&lp, 950.0f, 0.7f, sr);
    float ph = 0, t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        // a long low "bwaaah" with a sag at the end, heard from across the water
        float bend = t > 1.7f ? 1.0f - 0.05f * (t - 1.7f) : 1.0f;
        float f = 98.0f * bend * (1.0f + 0.002f * dsp_noise(&s));
        float dt = f / sr;
        ph += dt;
        if (ph >= 1) ph -= 1;
        float e = (t < 0.3f ? (t / 0.3f) * (t / 0.3f) : 1.0f) * (t > 1.75f ? dsp_exp(-(t - 1.75f) / 0.25f) : 1.0f);
        o[i] = bq_run(&lp, bq_run(&f1, sq_blep(ph, dt) * 0.6f + saw_blep(ph, dt) * 0.5f)) * e;
    }
    dsp_room(o, n, sr, 2.6f, 0.55f);
    dsp_fade(o, n, 0, (int)(0.3f * sr));
    return n;
}

static int s_bell(float* o, float sr) {
    int n = (int)(2.2f * sr);
    // a harbour bell: hum, prime, minor-third tierce, quint, nominal, plus a strike
    const float r[6] = {0.5f, 1.0f, 1.2f, 1.5f, 2.0f, 2.51f};
    const float a[6] = {0.55f, 1.0f, 0.6f, 0.3f, 0.45f, 0.18f};
    const float d[6] = {1.9f, 1.3f, 1.0f, 0.7f, 0.75f, 0.3f};
    const float f = 523.0f;
    for (int k = 0; k < 6; k++) {
        float fk = f * r[k];
        if (fk > sr * 0.45f) continue;
        double w = 6.283185307179586 * fk / sr;
        float c = (float)cos(w), sn = (float)sin(w), re = 1.0f, im = 0, e = a[k], dk = dsp_exp(-1.0f / (d[k] * sr));
        for (int i = 0; i < n; i++) {
            o[i] += e * im;
            float nre = re * c - im * sn; im = re * sn + im * c; re = nre;
            e *= dk;
        }
    }
    add_noise(o, n, sr, 0.0f, 0.5f, 0.0005f, 0.008f, 2800.0f, 1.0f, 0, SEED(0x5004));
    DspBiquad lp; bq_lp(&lp, 4200.0f, 0.7f, sr);
    for (int i = 0; i < n; i++) o[i] = bq_run(&lp, o[i]);
    dsp_room(o, n, sr, 2.2f, 0.4f);
    dsp_fade(o, n, 0, (int)(0.3f * sr));
    return n;
}

static int s_splash_small(float* o, float sr) {
    int n = (int)(0.45f * sr);
    uint32_t s = SEED(0x5005);
    add_chirp(o, n, sr, 0.0f, 0.05f, 650.0f * VARF(0.1f), 1350.0f, 0.55f, 0.002f, 0.018f, 0);
    DspBiquad lp; bq_lp(&lp, 4200.0f, 0.7f, sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) { t += 1.0f / sr; o[i] += bq_run(&lp, dsp_noise(&s)) * env_ar(t, 0.003f, 0.045f) * 0.7f; }
    for (int b = 0; b < 4; b++) {
        float t0 = 0.05f + 0.25f * dsp_rand01(&s);
        float f0 = 900.0f + 1400.0f * dsp_rand01(&s);
        add_chirp(o, n, sr, t0, 0.025f, f0, f0 * 1.5f, 0.1f * (1.0f - t0), 0.001f, 0.01f, 0);
    }
    dsp_fade(o, n, 0, (int)(0.08f * sr));
    return n;
}

static int s_rustle(float* o, float sr) {
    int n = (int)(0.75f * sr);
    uint32_t s = SEED(0x5006);
    DspBiquad body; bq_bp(&body, 800.0f, 1.0f, sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) { t += 1.0f / sr; o[i] = bq_run(&body, dsp_noise(&s)) * env_ar(t, 0.2f, 0.18f) * 0.25f; }
    // leaves: dense grains swelling in, then thinning out
    add_grains(o, n, sr, 0.02f, 0.55f, 70, 2000.0f, 6500.0f * VARF(-0.1f), 0.32f, 0.006f, SEED(0x5007));
    dsp_fade(o, n, (int)(0.02f * sr), (int)(0.12f * sr));
    return n;
}

// ---- private ambience samples

// town babble: several talkers with random syllables, pitch and vowels, far away, loopable
static int s_murmur(float* o, float sr) {
    const float L = 3.2f;
    int n = (int)(L * sr), x = (int)(0.4f * sr);
    static float tail[8000];
    if (x > 8000) x = 8000;
    static float buf[64000];
    int tot = n + x;
    if (tot > 64000) tot = 64000;
    memset(buf, 0, sizeof(float) * (size_t)tot);
    uint32_t s = SEED(0x6001);
    const float vf1[5] = {750, 500, 350, 600, 400}, vf2[5] = {1250, 1850, 2200, 1000, 800};
    for (int talker = 0; talker < 6; talker++) {
        VKey k[48];
        int nk = 0;
        float t = 0.25f * dsp_rand01(&s);
        float f0 = 110.0f + 160.0f * dsp_rand01(&s);
        // every talker has their own vocal tract, or the crowd shares one formant and hums
        float vt = 0.84f + 0.4f * dsp_rand01(&s);
        k[nk++] = (VKey){0, f0, 500 * vt, 1500 * vt, 2500 * vt, 0, 0.02f};
        while (t < (float)tot / sr && nk < 46) {
            int v = (int)(dsp_rand01(&s) * 4.99f);
            float du = 0.12f + 0.14f * dsp_rand01(&s);
            float pf = f0 * (0.9f + 0.25f * dsp_rand01(&s));
            float f1 = vf1[v] * vt * (0.88f + 0.24f * dsp_rand01(&s)), f2 = vf2[v] * vt;
            k[nk++] = (VKey){t + du * 0.3f, pf, f1, f2, 2500 * vt, 0.9f, 0.05f};
            k[nk++] = (VKey){t + du, pf * 0.95f, f1, f2, 2500 * vt, dsp_rand01(&s) < 0.3f ? 0.0f : 0.25f, 0.05f};
            t += du + (dsp_rand01(&s) < 0.2f ? 0.25f * dsp_rand01(&s) : 0.0f);
        }
        vox(buf, tot, sr, k, nk, 6, 4.0f, 0.12f, s + (uint32_t)talker * 977u, 0, 700.0f);
    }
    DspBiquad lp; bq_lp(&lp, 2300.0f, 0.7f, sr);
    for (int i = 0; i < tot; i++) buf[i] = bq_run(&lp, buf[i]);
    dsp_room(buf, tot, sr, 1.8f, 0.5f);
    for (int i = 0; i < n; i++) o[i] = buf[i];
    for (int i = 0; i < x; i++) tail[i] = buf[n + i];
    for (int i = 0; i < x; i++) {
        float u = (float)i / (float)x;
        o[i] = o[i] * sinf(u * DSP_PI * 0.5f) + tail[i] * cosf(u * DSP_PI * 0.5f);
    }
    return n;
}

static int s_cricket(float* o, float sr) {
    int n = (int)(0.18f * sr);
    float f = s_var ? 4850.0f : 4350.0f;
    int pulses = s_var ? 3 : 4;
    float ph = 0;
    for (int p = 0; p < pulses; p++) {
        int i0 = (int)((0.004f + 0.032f * (float)p) * sr), len = (int)(0.016f * sr);
        for (int i = 0; i < len && i0 + i < n; i++) {
            float u = (float)i / (float)len;
            float e = sinf(u * DSP_PI);
            ph += f * (1.0f + 0.01f * u) / sr;
            if (ph >= 1) ph -= 1;
            o[i0 + i] += e * e * (dsp_sinp(ph) + 0.08f * dsp_sinp(ph * 2.0f - (float)(int)(ph * 2.0f)));
        }
    }
    return n;
}

static int s_laugh(float* o, float sr) {
    int n = (int)(0.95f * sr);
    uint32_t s = SEED(0x6002);
    float f0 = s_var == 0 ? 190.0f : s_var == 1 ? 250.0f : 310.0f;
    int syl = 4 + (int)(dsp_rand01(&s) * 1.99f);
    VKey k[24];
    int nk = 0;
    float t = 0;
    for (int i = 0; i < syl && nk < 20; i++) {
        float pf = f0 * (1.15f - 0.07f * (float)i);
        k[nk++] = (VKey){t, pf, 750, 1300, 2500, 0.0f, 0.5f};
        k[nk++] = (VKey){t + 0.035f, pf, 760, 1300, 2500, 0.9f, 0.12f};
        k[nk++] = (VKey){t + 0.1f, pf * 0.95f, 720, 1250, 2500, 0.0f, 0.05f};
        t += 0.13f + 0.03f * dsp_rand01(&s);
    }
    k[nk++] = (VKey){t + 0.05f, f0, 700, 1250, 2500, 0, 0};
    vox(o, n, sr, k, nk, 10, 6.0f, 0.5f, SEED(0x6003), 0, 800.0f);
    DspBiquad lp; bq_lp(&lp, 2800.0f, 0.7f, sr);
    for (int i = 0; i < n; i++) o[i] = bq_run(&lp, o[i]);
    dsp_room(o, n, sr, 1.6f, 0.45f);
    dsp_fade(o, n, 0, (int)(0.1f * sr));
    return n;
}

static int s_creak(float* o, float sr) {
    int n = (int)(0.7f * sr);
    uint32_t s = SEED(0x6004);
    memset(s_ex, 0, sizeof(float) * (size_t)n);
    // stick-slip: an impulse train whose rate climbs and sags like a rope taking the load
    float ph = 0, t = 0, a = 0.55f * VARF(0.2f);
    for (int i = 0; i < n; i++, t += 1.0f / sr) {
        float u = t / 0.7f;
        float rate = (40.0f + 70.0f * sinf(u * DSP_PI)) * (1.0f + 0.15f * dsp_noise(&s));
        ph += rate / sr;
        float e = sinf(u * DSP_PI);
        if (ph >= 1.0f) { ph -= 1.0f; s_ex[i] += e * (0.7f + 0.3f * dsp_rand01(&s)); }
        s_ex[i] += 0.02f * e * dsp_noise(&s);
        if (i > 0) s_ex[i] = s_ex[i - 1] + (s_ex[i] - s_ex[i - 1]) * 0.45f;
    }
    const float f[3] = {320.0f * (1.0f + a * 0.2f), 760.0f, 1500.0f};
    const float q[3] = {6.0f, 8.0f, 6.0f};
    const float g[3] = {1.0f, 0.7f, 0.35f};
    resonate(o, s_ex, n, sr, f, q, g, 3);
    dsp_fade(o, n, (int)(0.02f * sr), (int)(0.1f * sr));
    return n;
}

static int s_clink(float* o, float sr) {
    int n = (int)(0.45f * sr);
    const float f0 = s_var ? 3150.0f : 2700.0f;
    add_bell(o, n, sr, 0.0f, f0, 0.8f, 0.14f, 0.6f);
    add_bell(o, n, sr, 0.0f, f0 * 1.41f, 0.4f, 0.1f, 0.3f);
    add_bell(o, n, sr, s_var ? 0.13f : 0.09f, f0 * 1.06f, 0.45f, 0.1f, 0.4f);
    add_noise(o, n, sr, 0.0f, 0.4f, 0.0002f, 0.001f, 5000.0f, 1.0f, 1, SEED(0x6005));
    dsp_room(o, n, sr, 1.4f, 0.25f);
    dsp_fade(o, n, 0, (int)(0.08f * sr));
    return n;
}

static int s_knock(float* o, float sr) {
    int n = (int)(0.38f * sr);
    uint32_t s = SEED(0x6006);
    memset(s_ex, 0, sizeof(float) * (size_t)n);
    int ni = (int)(0.004f * sr);
    for (int i = 0; i < ni; i++) s_ex[i] = dsp_noise(&s) * (1.0f - (float)i / (float)ni);
    float k = VARF(0.08f);
    const float f[3] = {120.0f * k, 265.0f * k, 540.0f * k};
    const float q[3] = {6.0f, 7.0f, 6.0f};
    const float g[3] = {2.4f, 1.2f, 0.5f};
    resonate(o, s_ex, n, sr, f, q, g, 3);
    DspBiquad lp; bq_lp(&lp, 600.0f, 0.7f, sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) { t += 1.0f / sr; o[i] += bq_run(&lp, dsp_noise(&s)) * env_ar(t, 0.02f, 0.12f) * 0.25f; }
    dsp_fade(o, n, 0, (int)(0.06f * sr));
    return n;
}

// ---------------------------------------------------------------- table

// ---------------------------------------------------------------- harbour and naval

static int s_cannon(float* o, float sr) {
    int n = (int)(0.9f * sr);
    uint32_t s = SEED(0x7001);
    DspBiquad lp; bq_lp(&lp, 900.0f * VARF(0.1f), 0.7f, sr);
    DspBiquad rl; bq_lp(&rl, 180.0f, 0.7f, sr);
    float ph = 0, t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        // body: a pitch-dropping sine through soft saturation
        float f = 36.0f * VARF(0.05f) + 90.0f * dsp_exp(-t / 0.035f);
        ph += f / sr;
        if (ph >= 1) ph -= 1;
        float body = dsp_sin(ph) * dsp_exp(-t / 0.22f) * 1.4f;
        body = tanhf(3.0f * body) * 0.7f;
        float nz = dsp_noise(&s);
        float blast = bq_run(&lp, nz) * dsp_exp(-t / 0.08f) * 3.4f;
        // the rumble rolling back off the harbour walls
        float rum = bq_run(&rl, nz) * (1.0f - dsp_exp(-t / 0.05f)) * dsp_exp(-t / 0.35f) * 2.2f;
        o[i] = body + blast + rum;
    }
    // the crack is what a small speaker gets to hear of it
    add_noise(o, n, sr, 0.0f, 3.0f, 0.0002f, 0.035f, 1500.0f * VARF(0.1f), 0.6f, 0, SEED(0x7002));
    dsp_room(o, n, sr, 1.6f, 0.25f);
    dsp_fade(o, n, 0, (int)(0.15f * sr));
    return n;
}

static int s_skip(float* o, float sr) {
    int n = (int)(0.3f * sr);
    // a slap on the surface, a bright plip as the ball leaves it, then a short spray
    add_noise(o, n, sr, 0.0f, 1.0f, 0.0004f, 0.012f, 1100.0f * VARF(0.15f), 1.4f, 0, SEED(0x7011));
    add_noise(o, n, sr, 0.0f, 0.5f, 0.0003f, 0.006f, 3200.0f, 1.0f, 0, SEED(0x7012));
    add_chirp(o, n, sr, 0.012f, 0.05f, 700.0f * VARF(0.12f), 1700.0f * VARF(0.1f), 0.45f, 0.002f, 0.018f, 0.1f);
    add_noise(o, n, sr, 0.02f, 0.35f, 0.01f, 0.05f, 4500.0f, 0.7f, 1, SEED(0x7013));
    add_grains(o, n, sr, 0.03f, 0.22f, 10, 1800.0f, 5200.0f, 0.12f, 0.004f, SEED(0x7014));
    dsp_fade(o, n, 0, (int)(0.06f * sr));
    return n;
}

static int s_splinter(float* o, float sr) {
    int n = (int)(0.5f * sr);
    uint32_t s = SEED(0x7021);
    memset(s_ex, 0, sizeof(float) * (size_t)n);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) { t += 1.0f / sr; s_ex[i] = dsp_noise(&s) * dsp_exp(-t / 0.003f); }
    // fibres letting go one after another, thinning out
    for (int c = 0; c < 22; c++) {
        float t0 = 0.01f + 0.3f * dsp_rand01(&s) * dsp_rand01(&s);
        int i0 = (int)(t0 * sr), len = (int)(0.0015f * sr);
        float a = 0.5f * (1.0f - t0 * 2.5f);
        for (int i = 0; i < len && i0 + i < n; i++) s_ex[i0 + i] += dsp_noise(&s) * a * dsp_sinp((float)i / (float)(2 * len));
    }
    const float f[4] = {210.0f * VARF(0.08f), 540.0f * VARF(0.08f), 1180.0f, 2600.0f};
    const float q[4] = {5.0f, 7.0f, 8.0f, 6.0f};
    const float g[4] = {0.6f, 0.9f, 0.9f, 0.6f};
    resonate(o, s_ex, n, sr, f, q, g, 4);
    // the dull thud of the plank behind it
    add_chirp(o, n, sr, 0.0f, 0.12f, 140.0f, 70.0f, 0.2f, 0.001f, 0.04f, 0.2f);
    dsp_fade(o, n, 0, (int)(0.1f * sr));
    return n;
}

static int s_hull_scrape(float* o, float sr) {
    int n = (int)(0.8f * sr);
    uint32_t s = SEED(0x7031);
    memset(s_ex, 0, sizeof(float) * (size_t)n);
    // grinding friction: noise kicked by stick-slip events whose rate wanders
    float ph = 0, t = 0, kick = 0;
    float kd = dsp_exp(-1.0f / (0.012f * sr));
    for (int i = 0; i < n; i++, t += 1.0f / sr) {
        float u = t / 0.8f;
        float env = sinf(fminf(u * 4.0f, 1.0f) * DSP_PI * 0.5f) * (1.0f - u * u);
        float rate = (55.0f + 40.0f * sinf(u * 5.0f)) * (1.0f + 0.3f * dsp_noise(&s));
        ph += rate / sr;
        if (ph >= 1.0f) { ph -= 1.0f; kick = 1.0f; }
        kick *= kd;
        s_ex[i] = dsp_noise(&s) * env * (0.35f + 0.9f * kick);
    }
    const float f[4] = {140.0f * VARF(0.1f), 330.0f * VARF(0.1f), 560.0f, 1250.0f};
    const float q[4] = {4.0f, 5.0f, 6.0f, 3.0f};
    const float g[4] = {1.0f, 0.8f, 0.5f, 0.3f};
    resonate(o, s_ex, n, sr, f, q, g, 4);
    for (int i = 0; i < n; i++) o[i] += s_ex[i] * 0.12f;
    dsp_fade(o, n, (int)(0.01f * sr), (int)(0.15f * sr));
    return n;
}

static int s_halyard(float* o, float sr) {
    int n = (int)(0.35f * sr);
    float f0 = s_var ? 1480.0f : 1260.0f;
    // a shackle on a hollow aluminium mast: inharmonic ring, a tick and a soft rope slap
    add_bell(o, n, sr, 0.0f, f0, 0.6f, 0.12f, 0.5f);
    add_bell(o, n, sr, 0.0f, f0 * 2.31f, 0.25f, 0.06f, 0.3f);
    add_noise(o, n, sr, 0.0f, 0.35f, 0.0003f, 0.003f, 3800.0f, 1.0f, 0, SEED(0x7041));
    add_noise(o, n, sr, 0.0f, 0.2f, 0.001f, 0.01f, 600.0f, 1.0f, 0, SEED(0x7042));
    dsp_fade(o, n, 0, (int)(0.08f * sr));
    return n;
}

static int s_stone_clank(float* o, float sr) {
    int n = (int)(0.45f * sr);
    // an iron ball off dressed stone: a hard crack, the ball's own short ring, a dense low knock
    add_noise(o, n, sr, 0.0f, 1.0f, 0.0001f, 0.0025f, 3000.0f * VARF(0.1f), 0.8f, 0, SEED(0x7061));
    add_bell(o, n, sr, 0.0f, 930.0f * VARF(0.06f), 0.45f, 0.05f, 0.7f);
    add_bell(o, n, sr, 0.0f, 2470.0f * VARF(0.05f), 0.25f, 0.03f, 0.5f);
    add_chirp(o, n, sr, 0.0f, 0.1f, 210.0f, 120.0f, 0.8f, 0.0005f, 0.025f, 0.3f);
    add_grains(o, n, sr, 0.005f, 0.12f, 8, 2500.0f, 7000.0f, 0.12f, 0.003f, SEED(0x7062));
    dsp_room(o, n, sr, 0.8f, 0.2f);
    dsp_fade(o, n, 0, (int)(0.1f * sr));
    return n;
}

static int s_mine_blast(float* o, float sr) {
    int n = (int)(1.5f * sr);
    uint32_t s = SEED(0x7071);
    DspBiquad lp; bq_lp(&lp, 260.0f, 0.8f, sr);
    DspBiquad sp; bq_bp(&sp, 1400.0f, 0.6f, sr);
    float ph = 0, t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        // the pressure wave through water: a deep, muffled thud with no crack
        float f = 28.0f + 60.0f * dsp_exp(-t / 0.05f);
        ph += f / sr;
        if (ph >= 1) ph -= 1;
        float thud = tanhf(1.6f * dsp_sin(ph) * dsp_exp(-t / 0.3f) * 1.2f);
        float nz = dsp_noise(&s);
        float boom = bq_run(&lp, nz) * dsp_exp(-t / 0.18f) * 1.8f;
        // then the column of water breaking the surface and raining back down
        float up = t > 0.12f ? (1.0f - dsp_exp(-(t - 0.12f) / 0.08f)) * dsp_exp(-(t - 0.12f) / 0.45f) : 0;
        o[i] = thud + boom + bq_run(&sp, nz) * up * 0.9f;
    }
    add_grains(o, n, sr, 0.35f, 1.3f, 40, 900.0f, 4500.0f, 0.12f, 0.01f, SEED(0x7072));
    dsp_fade(o, n, 0, (int)(0.3f * sr));
    return n;
}

static int s_arm_beep(float* o, float sr) {
    int n = (int)(0.3f * sr);
    // a terse two-step chirp, square-ish so it cuts through, with soft edges so it never stings
    add_chirp(o, n, sr, 0.0f, 0.12f, 1320.0f, 1320.0f, 0.5f, 0.002f, 0.025f, 0.3f);
    add_chirp(o, n, sr, 0.11f, 0.15f, 1760.0f, 1760.0f, 0.5f, 0.002f, 0.03f, 0.3f);
    return n;
}

// loopable outboard: firings complete whole cycles over the loop and the noise seam is crossfaded
static int s_motor_loop(float* o, float sr) {
    const float L = 0.5f, fire = 40.0f;
    int n = (int)(L * sr), x = (int)(0.08f * sr);
    uint32_t s = SEED(0x7051), sj = 0x7052;
    static float tail[4000];
    if (x > 4000) x = 4000;
    float jit[20];
    for (int k = 0; k < 20; k++) jit[k] = 0.8f + 0.4f * dsp_rand01(&sj);
    DspBiquad r1, r2, r3, wash;
    bq_bp(&r1, 170.0f, 2.5f, sr); bq_bp(&r2, 430.0f, 3.0f, sr); bq_bp(&r3, 1150.0f, 2.0f, sr);
    bq_bp(&wash, 700.0f, 0.8f, sr);
    for (int i = 0; i < n + x; i++) {
        float ph = (float)i / sr * fire;
        int cyc = (int)ph;
        float pulse = dsp_exp(-(ph - (float)cyc) * 7.0f) * jit[cyc % 20];
        float nz = dsp_noise(&s);
        float src = pulse * (0.7f + 0.6f * nz);
        float y = tanhf(2.2f * (bq_run(&r1, src) + bq_run(&r2, src) * 0.7f + bq_run(&r3, src) * 0.35f));
        y += bq_run(&wash, nz) * (0.25f + 0.15f * pulse);
        if (i < n) o[i] = y; else tail[i - n] = y;
    }
    for (int i = 0; i < x; i++) {
        float u = (float)i / (float)x;
        o[i] = o[i] * sinf(u * DSP_PI * 0.5f) + tail[i] * cosf(u * DSP_PI * 0.5f);
    }
    return n;
}

// the boot logo sting: the theme's pickup (5-1-2-3) on bells over a swelling f major 9 pad
static int s_sting(float* o, float sr) {
    int n = (int)(2.5f * sr);
    const float ka = dsp_exp(-1.0f / (0.35f * sr)), kd = dsp_exp(-1.0f / (1.1f * sr));
    // five chord tones; the middle two are detuned pairs for a slow shimmer
    const float pad[6] = {87.31f, 174.61f * 1.0015f, 174.61f * 0.9985f, 220.0f, 261.63f, 329.63f};
    const float pa[6] = {0.20f, 0.16f, 0.16f, 0.24f, 0.26f, 0.20f};
    for (int k = 0; k < 6; k++) {
        float p1 = 0, f1 = pad[k] / sr, ra = 1.0f, rd = pa[k];
        for (int i = 0; i < n; i++) {
            p1 += f1; if (p1 >= 1) p1 -= 1;
            o[i] += (1.0f - ra) * rd * dsp_sin(p1);
            ra *= ka; rd *= kd;
        }
    }
    const float mot[4] = {523.25f, 698.46f, 783.99f, 880.0f};   // C5 F5 G5 A5
    for (int k = 0; k < 4; k++) add_bell(o, n, sr, 0.13f * (float)k, mot[k], 0.34f, 0.35f, 0.5f);
    add_bell(o, n, sr, 0.62f, 698.46f, 0.3f, 0.65f, 0.45f);
    add_bell(o, n, sr, 0.62f, 1046.5f, 0.22f, 0.55f, 0.4f);
    add_bell(o, n, sr, 0.66f, 1760.0f, 0.12f, 0.5f, 0.3f);
    add_grains(o, n, sr, 0.62f, 1.9f, 26, 4500.0f, 9000.0f, 0.05f, 0.012f, SEED(0x7081));
    dsp_room(o, n, sr, 1.8f, 0.35f);
    dsp_fade(o, n, (int)(0.004f * sr), (int)(0.6f * sr));
    return n;
}

// ---------------------------------------------------------------- table games and crowds

static int s_clack(float* o, float sr) {
    int n = (int)(0.25f * sr);
    uint32_t s = SEED(0x7101);
    memset(s_ex, 0, sizeof(float) * (size_t)n);
    int k = (int)(0.0015f * sr);
    for (int i = 0; i < k; i++) s_ex[i] = dsp_noise(&s) * (1.0f - (float)i / (float)k);
    // a hard disc on a lacquered deck: bright, short wood modes over a small body knock
    const float f[4] = {880.0f * VARF(0.08f), 1730.0f * VARF(0.06f), 3050.0f, 4700.0f};
    const float q[4] = {9.0f, 11.0f, 12.0f, 10.0f};
    const float g[4] = {1.0f, 0.7f, 0.45f, 0.25f};
    resonate(o, s_ex, n, sr, f, q, g, 4);
    add_chirp(o, n, sr, 0.0f, 0.06f, 210.0f, 150.0f, 0.35f, 0.0005f, 0.015f, 0.2f);
    dsp_fade(o, n, 0, (int)(0.05f * sr));
    return n;
}

static int s_rail_ting(float* o, float sr) {
    int n = (int)(0.5f * sr);
    const float f0 = 1174.66f;
    add_bell(o, n, sr, 0.0f, f0, 0.5f, 0.18f, 0.6f);
    add_bell(o, n, sr, 0.0f, f0 * 2.76f, 0.3f, 0.1f, 0.4f);
    add_bell(o, n, sr, 0.0f, f0 * 0.53f, 0.25f, 0.12f, 0.3f);   // the post's heavier body
    add_noise(o, n, sr, 0.0f, 0.6f, 0.0003f, 0.003f, 3500.0f, 1.0f, 0, SEED(0x7111));
    dsp_fade(o, n, 0, (int)(0.1f * sr));
    return n;
}

static int s_goal_horn(float* o, float sr) {
    int n = (int)(1.7f * sr);
    // a big reed horn: a d major triad of band-limited saws, a hair flat at the attack, a little wobble
    const float f[3] = {146.8f, 185.0f, 220.0f};
    float ph[3] = {0.0f, 0.33f, 0.66f};
    DspBiquad lp; bq_lp(&lp, 1800.0f, 0.8f, sr);
    for (int i = 0; i < n; i++) {
        float t = (float)i / sr;
        float e = fminf(t / 0.06f, 1.0f) * (t < 1.35f ? 1.0f : dsp_exp(-(t - 1.35f) / 0.08f));
        float bend = 1.0f - 0.03f * dsp_exp(-t / 0.08f);
        float wob = 1.0f + 0.002f * dsp_sinp(5.5f * t - (float)(int)(5.5f * t));
        float y = 0;
        for (int k = 0; k < 3; k++) {
            float dt = f[k] * bend * wob / sr;
            ph[k] += dt;
            if (ph[k] >= 1) ph[k] -= 1;
            y += saw_blep(ph[k], dt);
        }
        o[i] = tanhf(1.5f * bq_run(&lp, y) * e * 0.4f);
    }
    dsp_room(o, n, sr, 2.0f, 0.3f);
    return n;
}

static int s_thunk(float* o, float sr) {
    int n = (int)(0.3f * sr);
    add_chirp(o, n, sr, 0.0f, 0.15f, 170.0f * VARF(0.06f), 95.0f, 0.8f, 0.0008f, 0.035f, 0.25f);
    add_noise(o, n, sr, 0.0f, 0.5f, 0.0005f, 0.006f, 650.0f * VARF(0.1f), 2.5f, 0, SEED(0x7121));
    add_noise(o, n, sr, 0.0f, 0.2f, 0.0003f, 0.002f, 2400.0f, 1.2f, 0, SEED(0x7122));
    dsp_fade(o, n, 0, (int)(0.06f * sr));
    return n;
}

static int s_plant(float* o, float sr) {
    int n = (int)(0.2f * sr);
    // felt-padded mallet set down hard: a muted thock with a dull low push
    add_noise(o, n, sr, 0.0f, 0.9f, 0.0006f, 0.008f, 420.0f * VARF(0.1f), 2.0f, 0, SEED(0x7131));
    add_chirp(o, n, sr, 0.0f, 0.08f, 130.0f, 85.0f, 0.6f, 0.0008f, 0.02f, 0.1f);
    add_noise(o, n, sr, 0.002f, 0.15f, 0.001f, 0.01f, 1900.0f, 3.0f, 0, SEED(0x7132));
    dsp_fade(o, n, 0, (int)(0.05f * sr));
    return n;
}

static int s_lunge(float* o, float sr) {
    int n = (int)(0.35f * sr);
    uint32_t s = SEED(0x7141);
    DspBiquad bp = {0};
    for (int i = 0; i < n; i++) {
        float t = (float)i / sr, u = t / 0.35f;
        if ((i & 15) == 0) bq_bp(&bp, (500.0f + 1700.0f * sinf(u * DSP_PI)) * VARF(0.1f), 1.3f, sr);
        float e = sinf(fminf(u / 0.45f, 1.0f) * DSP_PI * 0.5f) * (u < 0.45f ? 1.0f : dsp_exp(-(u - 0.45f) * 9.0f));
        o[i] = bq_run(&bp, dsp_noise(&s)) * e;
    }
    dsp_fade(o, n, 0, (int)(0.05f * sr));
    return n;
}

static int s_gasp(float* o, float sr) {
    int n = (int)(1.0f * sr);
    uint32_t s = SEED(0x7151);
    // a crowd catching its breath, then a short collective "oh"
    for (int v = 0; v < 8; v++) {
        float t0 = 0.025f * dsp_rand01(&s), f0 = 140.0f + 160.0f * dsp_rand01(&s), vt = 0.85f + 0.35f * dsp_rand01(&s);
        VKey k[5] = {
            {0.0f, f0, 700 * vt, 1300 * vt, 2500 * vt, 0.0f, 0.9f},
            {t0 + 0.04f, f0, 650 * vt, 1200 * vt, 2500 * vt, 0.55f, 0.85f},
            {t0 + 0.16f, f0 * 1.15f, 480 * vt, 850 * vt, 2400 * vt, 0.7f, 0.35f},
            {t0 + 0.55f, f0 * 1.05f, 450 * vt, 800 * vt, 2400 * vt, 0.35f, 0.3f},
            {t0 + 0.85f, f0, 450 * vt, 800 * vt, 2400 * vt, 0.0f, 0.2f},
        };
        vox(o, n, sr, k, 5, 8, 5.0f, 0.12f, s + (uint32_t)v * 131u, 0, 900.0f);
    }
    dsp_room(o, n, sr, 2.0f, 0.4f);
    dsp_fade(o, n, 0, (int)(0.2f * sr));
    return n;
}

static int s_applause(float* o, float sr) {
    int n = (int)(2.0f * sr);
    // a few hundred hand claps, palms and fingers, swelling in and trailing off
    add_grains(o, n, sr, 0.0f, 1.9f, 260, 900.0f, 2600.0f, 0.5f, 0.007f, SEED(0x7161));
    add_grains(o, n, sr, 0.0f, 1.9f, 120, 2400.0f, 5000.0f, 0.25f, 0.004f, SEED(0x7162));
    for (int i = 0; i < n; i++) {
        float t = (float)i / sr;
        o[i] *= fminf(t / 0.15f, 1.0f) * (t < 1.0f ? 1.0f : dsp_exp(-(t - 1.0f) / 0.4f));
    }
    dsp_room(o, n, sr, 2.2f, 0.45f);
    dsp_fade(o, n, 0, (int)(0.25f * sr));
    return n;
}

// ---------------------------------------------------------------- hand drums (bonfire beat)

// one drumhead mode: a sine that settles from f0 * (1 + bend) onto f0 as the hand leaves the skin
static void hd_mode(float* o, int n, float sr, float f0, float bend, float bend_t, float amp, float atk, float decay) {
    float ph = 0, kb = dsp_exp(-1.0f / (bend_t * sr)), eb = bend;
    int len = (int)((atk + decay * 7.0f) * sr);
    for (int i = 0; i < len && i < n; i++) {
        float t = (float)i / sr;
        ph += f0 * (1.0f + eb) / sr;
        if (ph >= 1.0f) ph -= 1.0f;
        eb *= kb;
        o[i] += amp * env_ar(t, atk, decay) * dsp_sin(ph);
    }
}

// open bass stroke in the middle of a goblet drum: the palm lands flat, the skin drops in pitch
// as it settles and the bowl booms underneath
static int s_drum_centre(float* o, float sr) {
    int n = (int)(0.6f * sr);
    float f = 104.0f * VARF(0.035f);
    hd_mode(o, n, sr, f, 0.16f, 0.022f, 1.0f, 0.0012f, 0.17f);
    hd_mode(o, n, sr, 71.0f * VARF(0.02f), 0.05f, 0.03f, 0.55f, 0.004f, 0.13f);
    // the head's overtones: circular membrane ratios over a looser mode set
    const float r[5] = {1.59f, 2.14f, 2.30f, 2.65f, 2.92f}, a[5] = {0.34f, 0.2f, 0.16f, 0.1f, 0.07f}, d[5] = {0.09f, 0.06f, 0.055f, 0.04f, 0.035f};
    for (int k = 0; k < 5; k++) hd_mode(o, n, sr, 176.0f * VARF(0.03f) * r[k], 0.06f, 0.015f, a[k], 0.0008f, d[k]);
    // the palm: a soft low thump and a muffled skin smack
    add_noise(o, n, sr, 0.0f, 0.75f, 0.0004f, 0.007f, 820.0f * VARF(0.08f), 0.8f, 0, SEED(0x7a01));
    add_noise(o, n, sr, 0.0f, 0.9f, 0.0006f, 0.012f, 260.0f, 1.0f, 0, SEED(0x7a02));
    for (int i = 0; i < n; i++) o[i] = tanhf(o[i] * 1.25f);
    dsp_room(o, n, sr, 0.7f, 0.08f);
    dsp_fade(o, n, 0, (int)(0.12f * sr));
    return n;
}

// tone stroke at the edge: fingers together off the rim, a ringing "pok" with a crisp skin snap
static int s_drum_rim(float* o, float sr) {
    int n = (int)(0.42f * sr);
    float f = 338.0f * VARF(0.03f);
    hd_mode(o, n, sr, f, 0.05f, 0.01f, 1.0f, 0.0006f, 0.085f);
    const float r[4] = {1.59f, 2.14f, 2.65f, 3.16f}, a[4] = {0.55f, 0.42f, 0.26f, 0.14f}, d[4] = {0.055f, 0.042f, 0.03f, 0.022f};
    for (int k = 0; k < 4; k++) hd_mode(o, n, sr, f * r[k], 0.03f, 0.008f, a[k], 0.0005f, d[k]);
    hd_mode(o, n, sr, 142.0f, 0.08f, 0.02f, 0.3f, 0.001f, 0.045f);
    add_noise(o, n, sr, 0.0f, 0.85f, 0.0002f, 0.0045f, 2300.0f * VARF(0.07f), 1.2f, 0, SEED(0x7a11));
    add_noise(o, n, sr, 0.0f, 0.35f, 0.0001f, 0.0022f, 4800.0f, 0.9f, 1, SEED(0x7a12));
    for (int i = 0; i < n; i++) o[i] = tanhf(o[i] * 1.15f);
    dsp_room(o, n, sr, 0.7f, 0.08f);
    dsp_fade(o, n, 0, (int)(0.08f * sr));
    return n;
}

// a hand clap in the open: three quick palm contacts through cupped hands, a short air tail
static int s_clap(float* o, float sr) {
    int n = (int)(0.3f * sr);
    uint32_t s = SEED(0x7a21);
    DspBiquad bp, cup, hi;
    bq_bp(&bp, 1350.0f * VARF(0.06f), 0.9f, sr);
    bq_bp(&cup, 880.0f * VARF(0.05f), 3.0f, sr);
    bq_hp(&hi, 3200.0f, 0.7f, sr);
    float bt[3] = {0, 0.0075f * VARF(0.15f), 0.0168f * VARF(0.1f)};
    const float ba[3] = {0.55f, 0.8f, 1.0f};
    for (int i = 0; i < n; i++) {
        float t = (float)i / sr, e = 0;
        for (int k = 0; k < 3; k++) if (t >= bt[k]) e += ba[k] * dsp_exp(-(t - bt[k]) / 0.0036f);
        if (t >= bt[2]) e += 0.32f * dsp_exp(-(t - bt[2]) / 0.05f);
        float x = dsp_noise(&s);
        o[i] = (bq_run(&bp, x) + 0.7f * bq_run(&cup, x) + 0.25f * bq_run(&hi, x)) * e;
    }
    dsp_room(o, n, sr, 0.9f, 0.14f);
    dsp_fade(o, n, 0, (int)(0.06f * sr));
    return n;
}

// burning wood: a dry snap, sometimes a resin pocket popping under it
static int s_crackle(float* o, float sr) {
    int n = (int)(0.16f * sr);
    uint32_t s = SEED(0x7a31);
    int clicks = 1 + (int)(dsp_rand01(&s) * 3.0f);
    for (int k = 0; k < clicks; k++) {
        float t0 = 0.012f * k + 0.006f * dsp_rand01(&s);
        add_noise(o, n, sr, t0, 0.9f - 0.2f * k, 0.0001f, 0.0011f + 0.0012f * dsp_rand01(&s), 2600.0f + 3200.0f * dsp_rand01(&s), 1.1f, 0, s + (uint32_t)k * 77u);
    }
    if (s_var != 1) add_noise(o, n, sr, 0.0f, 0.35f, 0.0005f, 0.009f, 380.0f * VARF(0.2f), 1.5f, 0, SEED(0x7a32));
    dsp_fade(o, n, 0, (int)(0.04f * sr));
    return n;
}

// ---- river run

// a paddle stroke: the blade bites in with a hollow plunge, pulls a swirl past, drips on the recovery
static int s_paddle(float* o, float sr) {
    int n = (int)(0.5f * sr);
    uint32_t s = SEED(0x9a11);
    add_chirp(o, n, sr, 0.0f, 0.07f, 240.0f * VARF(0.07f), 120.0f, 0.5f, 0.002f, 0.03f, 0.25f);
    DspBiquad bp, lp;
    bq_bp(&bp, 820.0f * VARF(0.08f), 0.8f, sr);
    bq_lp(&lp, 2400.0f, 0.7f, sr);
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float x = dsp_noise(&s);
        float sw = env_ar(t - 0.025f, 0.06f, 0.08f);
        o[i] += bq_run(&bp, x) * sw * 0.6f + bq_run(&lp, x) * env_ar(t, 0.002f, 0.022f) * 0.55f;
    }
    for (int b = 0; b < 6; b++) {
        float t0 = 0.05f + 0.2f * dsp_rand01(&s);
        float f0 = 480.0f + 900.0f * dsp_rand01(&s);
        add_chirp(o, n, sr, t0, 0.03f, f0, f0 * 1.7f, 0.11f, 0.001f, 0.012f, 0);
    }
    for (int b = 0; b < 3; b++) {
        float t0 = 0.3f + 0.14f * dsp_rand01(&s);
        float f0 = 1300.0f + 900.0f * dsp_rand01(&s);
        add_chirp(o, n, sr, t0, 0.02f, f0, f0 * 1.5f, 0.06f, 0.001f, 0.008f, 0);
    }
    dsp_fade(o, n, 0, (int)(0.1f * sr));
    return n;
}

// an inflated hull hitting rock: a dull resonant thump, a rubbery squeal as it slides, the slap of water
static int s_raft_rock(float* o, float sr) {
    int n = (int)(0.6f * sr);
    uint32_t s = SEED(0x9a21);
    float ph = 0, t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float f = (95.0f * VARF(0.06f) + 70.0f * dsp_exp(-t / 0.03f)) * (1.0f + 0.05f * dsp_sin(14.0f * t) * dsp_exp(-t / 0.08f));
        ph += f / sr;
        if (ph >= 1) ph -= 1;
        o[i] = (dsp_sin(ph) + 0.3f * dsp_sin(ph * 2.0f) + 0.12f * dsp_sin(ph * 3.0f)) * env_ar(t, 0.002f, 0.09f) * 0.9f;
    }
    DspBiquad bp, lo;
    bq_bp(&bp, 1250.0f * VARF(0.08f), 4.0f, sr);
    bq_lp(&lo, 700.0f, 0.7f, sr);
    t = -1.0f / sr;
    float slip = 0;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        // stick-slip squeal while the tube drags along the stone
        slip += (55.0f + 25.0f * dsp_sin(6.0f * t)) / sr;
        if (slip >= 1) slip -= 1;
        float g = (slip < 0.25f ? 1.0f : 0.3f) * env_ar(t - 0.03f, 0.03f, 0.08f);
        o[i] += bq_run(&bp, dsp_noise(&s)) * g * 0.35f;
        o[i] += bq_run(&lo, dsp_noise(&s)) * env_ar(t, 0.003f, 0.05f) * 0.5f;
    }
    for (int b = 0; b < 7; b++) {
        float t0 = 0.04f + 0.35f * dsp_rand01(&s) * dsp_rand01(&s);
        float f0 = 420.0f + 700.0f * dsp_rand01(&s);
        add_chirp(o, n, sr, t0, 0.035f, f0, f0 * 1.9f, 0.13f * (1.0f - t0), 0.002f, 0.015f, 0);
    }
    dsp_fade(o, n, 0, (int)(0.15f * sr));
    return n;
}

// a speed gate: two bright bell notes a major sixth apart with a shimmer of sparkle
static int s_gate_chime(float* o, float sr) {
    int n = (int)(0.9f * sr);
    add_bell(o, n, sr, 0.0f, 1318.5f, 0.55f, 0.35f, 0.5f);
    add_bell(o, n, sr, 0.07f, 2217.5f, 0.5f, 0.45f, 0.6f);
    add_bell(o, n, sr, 0.07f, 1108.7f, 0.2f, 0.5f, 0.2f);
    uint32_t s = SEED(0x9a31);
    for (int b = 0; b < 5; b++) {
        float t0 = 0.08f + 0.25f * dsp_rand01(&s);
        add_bell(o, n, sr, t0, 3500.0f + 2000.0f * dsp_rand01(&s), 0.05f, 0.08f, 0.8f);
    }
    dsp_fade(o, n, 0, (int)(0.2f * sr));
    return n;
}

static int s_note(float* o, float sr) {
    int n = (int)(1.3f * sr);
    add_bell(o, n, sr, 0.0f, 1046.5f, 0.8f, 0.42f, 0.4f);
    add_bell(o, n, sr, 0.0f, 1048.6f, 0.25f, 0.5f, 0.2f);
    dsp_fade(o, n, 0, (int)(0.25f * sr));
    return n;
}

// ---------------------------------------------------------------- fishing

// rod swish: a fast band sweep with the line hissing off the spool
static int s_cast_whoosh(float* o, float sr) {
    int n = (int)(0.5f * sr);
    uint32_t s = SEED(0x8001);
    DspBiquad bp = {0};
    for (int i = 0; i < n; i++) {
        float t = (float)i / sr, u = t / 0.5f;
        if ((i & 15) == 0) bq_bp(&bp, (700.0f + 2600.0f * sinf(fminf(u / 0.35f, 1.0f) * DSP_PI)) * VARF(0.08f), 1.6f, sr);
        float e = u < 0.18f ? u / 0.18f : dsp_exp(-(u - 0.18f) * 9.0f);
        o[i] = bq_run(&bp, dsp_noise(&s)) * e;
    }
    add_noise(o, n, sr, 0.06f, 0.16f, 0.01f, 0.09f, 6200.0f, 0.8f, 1, SEED(0x8002));
    add_chirp(o, n, sr, 0.05f, 0.25f, 2300.0f, 1500.0f, 0.04f, 0.01f, 0.08f, 0);
    dsp_fade(o, n, 0, (int)(0.08f * sr));
    return n;
}

// the drag singing: a fast ratchet buzz through two small resonances, loopable
static int s_line_zip(float* o, float sr) {
    const float L = 0.6f;
    int n = (int)(L * sr), x = (int)(0.1f * sr);
    uint32_t s = SEED(0x8011);
    static float tail[6000];
    if (x > 6000) x = 6000;
    DspBiquad r1, r2, hp;
    bq_bp(&r1, 1900.0f, 4.0f, sr); bq_bp(&r2, 3600.0f, 3.0f, sr); bq_hp(&hp, 4500.0f, 0.7f, sr);
    float ph = 0;
    for (int i = 0; i < n + x; i++) {
        float t = (float)i / sr;
        ph += 150.0f * (1.0f + 0.04f * dsp_sin(t * 7.0f)) / sr;
        float pulse = 0;
        if (ph >= 1.0f) { ph -= 1.0f; pulse = 0.8f + 0.2f * dsp_rand01(&s); }
        float nz = dsp_noise(&s);
        float src = pulse + nz * 0.08f;
        float y = bq_run(&r1, src) + bq_run(&r2, src) * 0.6f + bq_run(&hp, nz) * 0.25f;
        if (i < n) o[i] = y; else tail[i - n] = y;
    }
    for (int i = 0; i < x; i++) {
        float u = (float)i / (float)x;
        o[i] = o[i] * sinf(u * DSP_PI * 0.5f) + tail[i] * cosf(u * DSP_PI * 0.5f);
    }
    return n;
}

// reel ratchet: evenly spaced pawl clicks, so the loop has no seam
static int s_reel_click(float* o, float sr) {
    const int clicks = 9;
    const float L = 0.5f;
    int n = (int)(L * sr);
    for (int k = 0; k < clicks; k++) {
        float t0 = (k + 0.1f) * L / clicks;
        add_noise(o, n, sr, t0, 0.5f + 0.1f * (float)(k & 1), 0.0002f, 0.0035f, 3400.0f * ((k & 1) ? 1.08f : 1.0f), 3.0f, 0, SEED(0x8021 + (uint32_t)k));
        add_noise(o, n, sr, t0, 0.3f, 0.0002f, 0.002f, 6200.0f, 2.0f, 0, SEED(0x8031 + (uint32_t)k));
        add_chirp(o, n, sr, t0, 0.02f, 900.0f, 700.0f, 0.12f, 0.0005f, 0.004f, 0);
    }
    return n;
}

// a heavy fish taking at the surface: a deep thump, a body of water, spray falling back
static int s_strike_splash(float* o, float sr) {
    int n = (int)(1.0f * sr);
    uint32_t s = SEED(0x8041);
    add_chirp(o, n, sr, 0.0f, 0.18f, 130.0f * VARF(0.05f), 55.0f, 0.9f, 0.002f, 0.06f, 0.2f);
    DspBiquad lp, hp, bp;
    bq_lp(&lp, 1100.0f, 0.7f, sr); bq_hp(&hp, 2500.0f, 0.7f, sr); bq_bp(&bp, 500.0f, 1.2f, sr);
    for (int i = 0; i < n; i++) {
        float t = (float)i / sr;
        float x = dsp_noise(&s);
        o[i] += bq_run(&lp, x) * env_ar(t, 0.006f, 0.12f) * 1.4f + bq_run(&bp, x) * env_ar(t, 0.01f, 0.2f) * 0.9f
              + bq_run(&hp, x) * env_ar(t, 0.02f, 0.28f) * 0.45f;
    }
    for (int b = 0; b < 16; b++) {
        float t0 = 0.08f + 0.8f * dsp_rand01(&s) * dsp_rand01(&s);
        float f0 = 320.0f + 900.0f * dsp_rand01(&s);
        float du = 0.03f + 0.04f * dsp_rand01(&s);
        add_chirp(o, n, sr, t0, du, f0, f0 * 2.1f, 0.18f * (1.0f - t0), 0.002f, du * 0.5f, 0);
    }
    dsp_room(o, n, sr, 1.6f, 0.2f);
    dsp_fade(o, n, 0, (int)(0.15f * sr));
    return n;
}

// a wet slap: a fish flapping against the hands or the bucket
static int s_fish_flop(float* o, float sr) {
    int n = (int)(0.32f * sr);
    add_noise(o, n, sr, 0.0f, 1.0f, 0.0008f, 0.012f, 1300.0f * VARF(0.12f), 1.1f, 0, SEED(0x8051));
    add_noise(o, n, sr, 0.003f, 0.5f, 0.001f, 0.03f, 650.0f, 2.0f, 0, SEED(0x8052));
    add_chirp(o, n, sr, 0.0f, 0.08f, 190.0f * VARF(0.08f), 110.0f, 0.5f, 0.001f, 0.025f, 0.2f);
    add_noise(o, n, sr, 0.0f, 0.25f, 0.002f, 0.04f, 4200.0f, 0.9f, 1, SEED(0x8053));
    add_chirp(o, n, sr, 0.09f + 0.02f * (float)s_var, 0.03f, 1400.0f, 2600.0f, 0.06f, 0.002f, 0.01f, 0);
    dsp_fade(o, n, 0, (int)(0.06f * sr));
    return n;
}

// a float landing: a bubble bloop and a flick of spray
static int s_plop(float* o, float sr) {
    int n = (int)(0.45f * sr);
    uint32_t s = SEED(0x8061);
    add_chirp(o, n, sr, 0.0f, 0.07f, 420.0f * VARF(0.12f), 1000.0f, 0.75f, 0.001f, 0.03f, 0);
    add_chirp(o, n, sr, 0.0f, 0.04f, 160.0f, 110.0f, 0.3f, 0.001f, 0.015f, 0);
    DspBiquad lp;
    bq_lp(&lp, 3800.0f, 0.7f, sr);
    for (int i = 0; i < n; i++) {
        float t = (float)i / sr;
        o[i] += bq_run(&lp, dsp_noise(&s)) * env_ar(t, 0.002f, 0.03f) * 0.45f;
    }
    for (int b = 0; b < 3; b++) {
        float t0 = 0.07f + 0.2f * dsp_rand01(&s), f0 = 1000.0f + 1200.0f * dsp_rand01(&s);
        add_chirp(o, n, sr, t0, 0.025f, f0, f0 * 1.6f, 0.08f, 0.001f, 0.01f, 0);
    }
    dsp_fade(o, n, 0, (int)(0.08f * sr));
    return n;
}

// a loaded rod and reel: stick-slip through the stiff resonances of a graphite blank
static int s_rod_creak(float* o, float sr) {
    int n = (int)(0.5f * sr);
    uint32_t s = SEED(0x8071);
    memset(s_ex, 0, sizeof(float) * (size_t)n);
    float ph = 0, t = 0;
    for (int i = 0; i < n; i++, t += 1.0f / sr) {
        float u = t / 0.5f;
        float rate = (70.0f + 110.0f * sinf(u * DSP_PI)) * (1.0f + 0.2f * dsp_noise(&s)) * VARF(0.15f);
        ph += rate / sr;
        float e = sinf(u * DSP_PI);
        if (ph >= 1.0f) { ph -= 1.0f; s_ex[i] += e * (0.6f + 0.4f * dsp_rand01(&s)); }
        s_ex[i] += 0.015f * e * dsp_noise(&s);
        if (i > 0) s_ex[i] = s_ex[i - 1] + (s_ex[i] - s_ex[i - 1]) * 0.55f;
    }
    const float f[3] = {520.0f, 1240.0f, 2600.0f};
    const float q[3] = {7.0f, 9.0f, 6.0f};
    const float g[3] = {1.0f, 0.75f, 0.3f};
    resonate(o, s_ex, n, sr, f, q, g, 3);
    dsp_fade(o, n, (int)(0.02f * sr), (int)(0.08f * sr));
    return n;
}

// the line parting: a crack, a falling twang and the slack whipping back
// ---------------------------------------------------------------- beach bocce

// a heavy ball landing in dry sand: a soft low thump, then the grains spraying out
static int s_sand_thud(float* o, float sr) {
    int n = (int)(0.32f * sr);
    add_chirp(o, n, sr, 0.0f, 0.12f, 120.0f * VARF(0.06f), 70.0f, 0.75f, 0.0015f, 0.04f, 0.2f);
    add_noise(o, n, sr, 0.0f, 0.55f, 0.002f, 0.03f, 520.0f * VARF(0.12f), 1.4f, 0, SEED(0xb0c1));
    add_noise(o, n, sr, 0.006f, 0.22f, 0.004f, 0.09f, 3600.0f * VARF(0.1f), 1.1f, 0, SEED(0xb0c2));
    dsp_fade(o, n, 0, (int)(0.08f * sr));
    return n;
}

// a ball rolling through sand: a low rumble with sparse crunches, crossfaded into a seamless loop
static int s_sand_roll(float* o, float sr) {
    const float L = 1.0f;
    int n = (int)(L * sr), x = (int)(0.2f * sr);
    uint32_t s = SEED(0xb0c3);
    DspBiquad lp, bp;
    bq_lp(&lp, 900.0f, 0.7f, sr);
    bq_bp(&bp, 2600.0f, 1.2f, sr);
    static float tail[8000];
    if (x > 8000) x = 8000;
    float g = 0;
    for (int i = 0; i < n + x; i++) {
        float nz = dsp_noise(&s);
        if (dsp_rand01(&s) < 0.004f) g = 1.0f;
        g *= 0.995f;
        float y = bq_run(&lp, nz) * 0.6f + bq_run(&bp, nz) * (0.12f + 0.5f * g);
        if (i < n) o[i] = y; else tail[i - n] = y;
    }
    for (int i = 0; i < x; i++) {
        float u = (float)i / (float)x;
        o[i] = o[i] * u + tail[i] * (1 - u);
    }
    return n;
}

// a measuring tape running out: quick metal ticks, slowing a touch, over the blade's hiss
static int s_tape(float* o, float sr) {
    int n = (int)(0.5f * sr);
    for (int k = 0; k < 14; k++) {
        float t0 = 0.012f + k * 0.026f * (1 + 0.02f * k);
        add_noise(o, n, sr, t0, 0.5f - 0.02f * k, 0.0002f, 0.004f, 4200.0f * VARF(0.05f), 4.0f, 0, SEED(0xb0c4) + (uint32_t)k);
    }
    add_noise(o, n, sr, 0.0f, 0.12f, 0.02f, 0.3f, 6000.0f, 0.8f, 0, SEED(0xb0c5));
    dsp_fade(o, n, 0, (int)(0.05f * sr));
    return n;
}

static int s_line_snap(float* o, float sr) {
    int n = (int)(0.6f * sr);
    uint32_t s = SEED(0x8081);
    add_noise(o, n, sr, 0.0f, 1.0f, 0.0002f, 0.003f, 3000.0f, 0.6f, 1, SEED(0x8082));
    add_chirp(o, n, sr, 0.0f, 0.35f, 1700.0f, 700.0f, 0.5f, 0.0005f, 0.08f, 0.35f);
    add_chirp(o, n, sr, 0.0f, 0.25f, 2600.0f, 1200.0f, 0.2f, 0.0005f, 0.05f, 0);
    DspBiquad bp = {0};
    for (int i = 0; i < n; i++) {
        float t = (float)i / sr, u = t / 0.6f;
        if ((i & 15) == 0) bq_bp(&bp, 2600.0f - 1900.0f * u, 1.4f, sr);
        o[i] += bq_run(&bp, dsp_noise(&s)) * env_ar(t - 0.02f, 0.02f, 0.09f) * 0.4f;
    }
    dsp_fade(o, n, 0, (int)(0.1f * sr));
    return n;
}

typedef struct { SfxFn fn; float sr, gain, rev, duck; uint8_t max_inst, loop, nvar; float vary; } SfxDef;

static const SfxDef k_defs[AUD_SFX_TOTAL] = {
    //                 fn             rate   gain   rev    duck   inst loop var vary
    [SFX_UI_MOVE]    = {s_ui_move,    48000, 0.357f, 0.03f, 0,     2, 0, 2, 0.02f},
    [SFX_UI_SELECT]  = {s_ui_select,  32000, 0.159f, 0.10f, 0,     2, 0, 1, 0.00f},
    [SFX_UI_BACK]    = {s_ui_back,    32000, 0.179f, 0.08f, 0,     2, 0, 1, 0.00f},
    [SFX_UI_ERROR]   = {s_ui_error,   32000, 0.188f, 0.04f, 0,     2, 0, 1, 0.00f},
    [SFX_UI_TOGGLE]  = {s_ui_toggle,  48000, 0.610f, 0.04f, 0,     2, 0, 1, 0.02f},
    [SFX_COUNT_BEEP] = {s_count_beep, 32000, 0.151f, 0.10f, 0.15f, 2, 0, 1, 0.00f},
    [SFX_COUNT_GO]   = {s_count_go,   32000, 0.142f, 0.15f, 0.35f, 2, 0, 1, 0.00f},
    [SFX_WHISTLE]    = {s_whistle,    24000, 0.131f, 0.14f, 0.30f, 2, 0, 1, 0.00f},
    [SFX_TICK]       = {s_tick,       48000, 0.783f, 0.06f, 0,     2, 0, 2, 0.00f},
    [SFX_TIMEUP]     = {s_timeup,     24000, 0.383f, 0.14f, 0.50f, 1, 0, 1, 0.00f},
    [SFX_FANFARE]    = {s_fanfare,    20000, 0.349f, 0.18f, 0.55f, 1, 0, 2, 0.00f},
    [SFX_SPARKLE]    = {s_sparkle,    32000, 0.097f, 0.28f, 0,     3, 0, 1, 0.00f},
    [SFX_CHEER]      = {s_cheer,      16000, 0.315f, 0.10f, 0.30f, 2, 0, 1, 0.00f},
    [SFX_AWW]        = {s_aww,        16000, 0.276f, 0.10f, 0.30f, 2, 0, 2, 0.00f},
    [SFX_POP]        = {s_pop,        32000, 0.388f, 0.08f, 0,     4, 0, 3, 0.05f},
    [SFX_SPLAT]      = {s_splat,      24000, 0.719f, 0.08f, 0,     4, 0, 3, 0.05f},
    [SFX_THROW]      = {s_throw,      24000, 0.243f, 0.05f, 0,     4, 0, 3, 0.05f},
    [SFX_HIT]        = {s_hit,        32000, 0.750f, 0.06f, 0,     4, 0, 3, 0.04f},
    [SFX_BOING]      = {s_boing,      32000, 0.441f, 0.08f, 0,     3, 0, 2, 0.03f},
    [SFX_SPLASH]     = {s_splash,     24000, 0.480f, 0.12f, 0,     3, 0, 3, 0.05f},
    [SFX_DASH]       = {s_dash,       32000, 0.484f, 0.05f, 0,     4, 0, 2, 0.04f},
    [SFX_BUMP]       = {s_bump,       24000, 0.534f, 0.06f, 0,     4, 0, 3, 0.05f},
    [SFX_COIN]       = {s_coin,       32000, 0.190f, 0.12f, 0,     3, 0, 1, 0.00f},
    [SFX_COMBO]      = {s_combo,      24000, 0.170f, 0.18f, 0,     2, 0, 1, 0.00f},
    [SFX_RING]       = {s_ring,       24000, 0.214f, 0.28f, 0,     3, 0, 1, 0.00f},
    [SFX_BOOST]      = {s_boost,      24000, 0.261f, 0.10f, 0,     3, 0, 1, 0.00f},
    [SFX_FALL]       = {s_fall,       24000, 0.068f, 0.10f, 0,     3, 0, 1, 0.00f},
    [SFX_STEP]       = {s_step,       24000, 0.436f, 0.02f, 0,     4, 0, 3, 0.06f},
    [SFX_JUMP]       = {s_jump,       32000, 0.287f, 0.05f, 0,     4, 0, 2, 0.03f},
    [SFX_LAND]       = {s_land,       24000, 0.513f, 0.04f, 0,     4, 0, 3, 0.05f},
    [SFX_BREAK]      = {s_break,      32000, 1.040f, 0.10f, 0,     3, 0, 3, 0.05f},
    [SFX_WIND]       = {s_wind,       24000, 0.108f, 0.00f, 0,     4, 1, 1, 0.00f},
    [SFX_VOICE_YAY]  = {s_v_yay,      24000, 0.277f, 0.08f, 0,     4, 0, 2, 0.02f},
    [SFX_VOICE_OOF]  = {s_v_oof,      24000, 0.380f, 0.06f, 0,     4, 0, 2, 0.02f},
    [SFX_VOICE_HUH]  = {s_v_huh,      24000, 0.226f, 0.08f, 0,     4, 0, 1, 0.02f},
    [SFX_VOICE_HMM]  = {s_v_hmm,      24000, 0.164f, 0.08f, 0,     4, 0, 1, 0.02f},
    // pass 2: ui texture, footsteps, world, private ambience samples
    [SFX_UI_WHOOSH]    = {s_ui_whoosh,    32000, 0.112f, 0.12f, 0,     2, 0, 1, 0.03f},
    [SFX_UI_SLIDE]     = {s_ui_slide,     48000, 0.271f, 0.02f, 0,     3, 0, 2, 0.03f},
    [SFX_UI_CAROUSEL]  = {s_ui_carousel,  48000, 0.238f, 0.05f, 0,     3, 0, 2, 0.02f},
    [SFX_UI_TYPE]      = {s_ui_type,      48000, 0.220f, 0.03f, 0,     4, 0, 3, 0.03f},
    [SFX_UI_TOAST]     = {s_ui_toast,     32000, 0.086f, 0.12f, 0,     2, 0, 1, 0.00f},
    [SFX_UI_CONFIRM]   = {s_ui_confirm,   32000, 0.236f, 0.14f, 0.15f, 2, 0, 1, 0.00f},
    [SFX_FOOT_SAND]    = {s_foot_sand,    24000, 0.245f, 0.02f, 0,     4, 0, 3, 0.07f},
    [SFX_FOOT_WOOD]    = {s_foot_wood,    24000, 0.642f, 0.04f, 0,     4, 0, 3, 0.06f},
    [SFX_FOOT_STONE]   = {s_foot_stone,   32000, 0.467f, 0.04f, 0,     4, 0, 3, 0.06f},
    [SFX_FOOT_GRASS]   = {s_foot_grass,   24000, 0.138f, 0.02f, 0,     4, 0, 3, 0.07f},
    [SFX_FOOT_WATER]   = {s_foot_water,   24000, 0.154f, 0.05f, 0,     4, 0, 3, 0.07f},
    [SFX_GULL]         = {s_gull,         16000, 0.079f, 0.15f, 0,     3, 0, 2, 0.05f},
    [SFX_WAVE_LAP]     = {s_wave_lap,     16000, 0.265f, 0.10f, 0,     3, 0, 2, 0.06f},
    [SFX_FOGHORN]      = {s_foghorn,      12000, 0.183f, 0.15f, 0,     1, 0, 1, 0.00f},
    [SFX_BELL]         = {s_bell,         12000, 0.136f, 0.15f, 0,     2, 0, 1, 0.00f},
    [SFX_SPLASH_SMALL] = {s_splash_small, 24000, 0.351f, 0.10f, 0,     3, 0, 2, 0.06f},
    [SFX_RUSTLE]       = {s_rustle,       16000, 0.175f, 0.06f, 0,     3, 0, 2, 0.05f},
    [AMBX_MURMUR]      = {s_murmur,       12000, 0.402f, 0.10f, 0,     1, 1, 1, 0.00f},
    [AMBX_CRICKET]     = {s_cricket,      16000, 0.423f, 0.12f, 0,     4, 0, 2, 0.03f},
    [AMBX_LAUGH]       = {s_laugh,        16000, 0.579f, 0.12f, 0,     2, 0, 2, 0.06f},
    [AMBX_CREAK]       = {s_creak,        16000, 0.544f, 0.10f, 0,     2, 0, 2, 0.06f},
    [AMBX_CLINK]       = {s_clink,        24000, 0.338f, 0.10f, 0,     3, 0, 2, 0.05f},
    [AMBX_KNOCK]       = {s_knock,        16000, 0.831f, 0.08f, 0,     2, 0, 2, 0.06f},
    [SFX_CANNON]       = {s_cannon,       16000, 0.686f, 0.12f, 0.20f, 2, 0, 2, 0.04f},
    [SFX_SKIP]         = {s_skip,         24000, 0.243f, 0.10f, 0,     3, 0, 3, 0.08f},
    [SFX_SPLINTER]     = {s_splinter,     24000, 0.814f, 0.12f, 0.08f, 2, 0, 2, 0.06f},
    [SFX_HULL_SCRAPE]  = {s_hull_scrape,  16000, 0.120f, 0.10f, 0,     2, 0, 2, 0.06f},
    [SFX_STONE_CLANK]  = {s_stone_clank,  24000, 0.454f, 0.12f, 0,     3, 0, 2, 0.06f},
    [SFX_MINE_BLAST]   = {s_mine_blast,   16000, 0.282f, 0.10f, 0.25f, 2, 0, 1, 0.05f},
    [SFX_ARM_BEEP]     = {s_arm_beep,     24000, 0.133f, 0.04f, 0,     2, 0, 1, 0.00f},
    [SFX_MOTOR_LOOP]   = {s_motor_loop,   16000, 0.173f, 0.02f, 0,     4, 1, 1, 0.00f},
    [SFX_STING]        = {s_sting,        22050, 0.163f, 0.10f, 0,     1, 0, 1, 0.00f},
    [SFX_CLACK]        = {s_clack,        24000, 0.846f, 0.08f, 0,     4, 0, 3, 0.06f},
    [SFX_RAIL_TING]    = {s_rail_ting,    24000, 0.156f, 0.12f, 0,     3, 0, 1, 0.00f},
    [SFX_GOAL_HORN]    = {s_goal_horn,    16000, 0.273f, 0.15f, 0.35f, 1, 0, 1, 0.00f},
    [SFX_THUNK]        = {s_thunk,        16000, 0.207f, 0.06f, 0,     2, 0, 2, 0.05f},
    [SFX_PLANT]        = {s_plant,        24000, 0.351f, 0.05f, 0,     3, 0, 2, 0.06f},
    [SFX_LUNGE]        = {s_lunge,        24000, 0.100f, 0.06f, 0,     3, 0, 2, 0.08f},
    [SFX_GASP]         = {s_gasp,         16000, 0.136f, 0.12f, 0.15f, 1, 0, 1, 0.04f},
    [SFX_APPLAUSE]     = {s_applause,     16000, 0.155f, 0.10f, 0.20f, 1, 0, 1, 0.00f},
    [SFX_PADDLE]       = {s_paddle,       24000, 0.252f, 0.06f, 0,     4, 0, 3, 0.07f},
    [SFX_RAFT_ROCK]    = {s_raft_rock,    24000, 0.540f, 0.08f, 0,     3, 0, 2, 0.06f},
    [SFX_GATE_CHIME]   = {s_gate_chime,   32000, 0.156f, 0.22f, 0,     3, 0, 1, 0.00f},
    [SFX_CAST_WHOOSH]  = {s_cast_whoosh,  24000, 0.260f, 0.06f, 0,     4, 0, 2, 0.06f},
    [SFX_LINE_ZIP]     = {s_line_zip,     24000, 0.120f, 0.02f, 0,     4, 1, 1, 0.00f},
    [SFX_REEL_CLICK]   = {s_reel_click,   24000, 0.220f, 0.02f, 0,     4, 1, 1, 0.00f},
    [SFX_STRIKE_SPLASH]= {s_strike_splash,24000, 0.480f, 0.12f, 0.10f, 3, 0, 2, 0.05f},
    [SFX_FISH_FLOP]    = {s_fish_flop,    24000, 0.420f, 0.05f, 0,     4, 0, 3, 0.06f},
    [SFX_PLOP]         = {s_plop,         24000, 0.340f, 0.08f, 0,     4, 0, 2, 0.06f},
    [SFX_ROD_CREAK]    = {s_rod_creak,    16000, 0.280f, 0.08f, 0,     3, 0, 2, 0.06f},
    [SFX_LINE_SNAP]    = {s_line_snap,    24000, 0.320f, 0.10f, 0.08f, 2, 0, 1, 0.03f},
    [SFX_SAND_THUD]    = {s_sand_thud,    16000, 0.300f, 0.05f, 0,     3, 0, 2, 0.06f},
    [SFX_SAND_ROLL]    = {s_sand_roll,    16000, 0.200f, 0.02f, 0,     2, 1, 1, 0.00f},
    [SFX_TAPE]         = {s_tape,         32000, 0.220f, 0.04f, 0,     2, 0, 1, 0.03f},
    [SFX_NOTE]         = {s_note,         32000, 0.170f, 0.26f, 0,     6, 0, 1, 0.00f},
    [AMBX_HALYARD]     = {s_halyard,      24000, 0.342f, 0.15f, 0,     3, 0, 2, 0.05f},
    [SFX_DRUM_CENTRE]  = {s_drum_centre,  32000, 0.386f, 0.05f, 0,     6, 0, 3, 0.015f},
    [SFX_DRUM_RIM]     = {s_drum_rim,     32000, 0.381f, 0.05f, 0,     6, 0, 3, 0.015f},
    [SFX_CLAP]         = {s_clap,         32000, 0.642f, 0.06f, 0,     4, 0, 3, 0.03f},
    [AMBX_CRACKLE]     = {s_crackle,      32000, 1.670f, 0.04f, 0,     4, 0, 3, 0.10f},
};

#define PC(n) (1u << (n))
enum { PC_C, PC_CS, PC_D, PC_EB, PC_E, PC_F, PC_FS, PC_G, PC_AB, PC_A, PC_BB, PC_B };
static const struct { uint8_t id, tune, root; uint16_t notes; } k_tuned[] = {
    {SFX_COUNT_BEEP, TUNE_FIFTH, PC_A, 0},
    {SFX_COUNT_GO, TUNE_TONIC, PC_A, 0},
    {SFX_TIMEUP, TUNE_KEY, PC_BB, 0},
    {SFX_GOAL_HORN, TUNE_KEY, PC_D, 0},
    {SFX_BELL, TUNE_KEY, PC_C, 0},
    {SFX_FANFARE, TUNE_MAJOR, PC_F, 0},
    {SFX_SPARKLE, TUNE_SCALE, PC_C, PC(PC_C) | PC(PC_D) | PC(PC_E) | PC(PC_G) | PC(PC_A)},
    {SFX_COIN, TUNE_CHORD, PC_E, PC(PC_A) | PC(PC_E)},
    {SFX_COMBO, TUNE_CHORD, PC_E, PC(PC_E) | PC(PC_G) | PC(PC_B)},
    {SFX_RING, TUNE_CHORD, PC_E, PC(PC_E) | PC(PC_B)},
    {SFX_GATE_CHIME, TUNE_CHORD, PC_CS, PC(PC_CS) | PC(PC_E)},
    {SFX_RAIL_TING, TUNE_CHORD, PC_D, PC(PC_D)},
    {SFX_UI_TOAST, TUNE_CHORD, PC_C, PC(PC_C) | PC(PC_G)},
};

static AudSfx s_sfx[AUD_SFX_TOTAL];

void aud_sfx_reset_round_robin(void) {
    for (int i = 0; i < AUD_SFX_TOTAL; i++) s_sfx[i].last_var = 0xff;
}

// set once an entry is complete; the mixer may be running while later ids are still rendering
static volatile uint8_t s_ready[AUD_SFX_TOTAL];

const AudSfx* aud_sfx_get(int id) {
    if (id < 0 || id >= AUD_SFX_TOTAL) return NULL;
    return &s_sfx[id];
}

int aud_sfx_ready(int id) { return id >= 0 && id < AUD_SFX_TOTAL && s_ready[id]; }

void aud_sfx_build(int i, float* scratch, int scratch_len) {
    if (i < 0 || i >= AUD_SFX_TOTAL || s_ready[i]) return;
    {
        const SfxDef* d = &k_defs[i];
        // ids without a recipe yet stay silent instead of calling a null generator
        if (!d->fn) { memset(&s_sfx[i], 0, sizeof s_sfx[i]); s_sfx[i].last_var = 0xff; return; }
        float sc = 0;
        int nv = d->nvar < 1 ? 1 : d->nvar > AUD_SFX_VARS ? AUD_SFX_VARS : d->nvar;
        for (int v = 0; v < nv; v++) {
            s_var = v;
            int clear = (int)(3.5f * d->sr);
            if (clear > scratch_len) clear = scratch_len;
            memset(scratch, 0, sizeof(float) * (size_t)clear);
            int n = d->fn(scratch, d->sr);
            if (n > scratch_len) n = scratch_len;
            // a whisper of fade at both ends guarantees no click even if a recipe ends hot
            if (!d->loop) dsp_fade(scratch, n, 8, 32);
            // variants share variant 0's scale so their loudness matches
            s_sfx[i].var[v] = aud_make_sample(scratch, n, d->sr, 0, 0, d->loop, &sc);
        }
        s_var = 0;
        s_sfx[i].s = s_sfx[i].var[0];
        s_sfx[i].nvar = (uint8_t)nv;
        s_sfx[i].last_var = 0xff;
        s_sfx[i].vary = d->vary;
        s_sfx[i].gain = d->gain;
        s_sfx[i].rev = d->rev;
        s_sfx[i].duck = d->duck;
        s_sfx[i].max_inst = d->max_inst;
        for (unsigned k = 0; k < sizeof k_tuned / sizeof k_tuned[0]; k++) {
            if (k_tuned[k].id != i) continue;
            s_sfx[i].tune = k_tuned[k].tune;
            s_sfx[i].root = k_tuned[k].root;
            s_sfx[i].notes = k_tuned[k].notes;
        }
        __sync_synchronize();
        s_ready[i] = 1;
        if (g_aud_prof) { char nm[8] = {'s', 'f', 'x', (char)('0' + i / 10), (char)('0' + i % 10), 0}; g_aud_prof(nm); }
    }
}
