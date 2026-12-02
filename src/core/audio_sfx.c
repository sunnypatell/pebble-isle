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
    const float fr[3] = {1760.0f, 2217.5f, 2637.0f};
    const float am[3] = {1.0f, 0.3f, 0.35f};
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
    // pickup triplet into a bright f6/9 hit, top voice resolving a 9th to the 3rd
    add_brass(o, n, sr, 0.000f, 0.06f, 523.25f, 0.5f);
    add_brass(o, n, sr, 0.085f, 0.06f, 587.33f, 0.5f);
    add_brass(o, n, sr, 0.170f, 0.06f, 659.26f, 0.55f);
    const float ch[5] = {174.61f, 349.23f, 440.0f, 587.33f, 783.99f};
    for (int k = 0; k < 5; k++) add_brass(o, n, sr, 0.26f, 0.85f, ch[k], k == 0 ? 0.45f : 0.36f);
    add_brass(o, n, sr, 0.26f, 0.26f, 1174.66f, 0.42f);
    add_brass(o, n, sr, 0.56f, 0.55f, 880.0f, 0.42f);
    add_bell(o, n, sr, 0.26f, 1396.9f, 0.22f, 0.45f, 0.4f);
    add_bell(o, n, sr, 0.31f, 1760.0f, 0.2f, 0.45f, 0.4f);
    add_bell(o, n, sr, 0.36f, 2349.3f, 0.16f, 0.5f, 0.4f);
    add_chirp(o, n, sr, 0.26f, 0.6f, 87.3f, 82.0f, 0.55f, 0.002f, 0.22f, 0);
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
    for (int v = 0; v < 8; v++) {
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
    for (int v = 0; v < 8; v++) {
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
        o[i] = body + bq_run(&bp, dsp_noise(&s)) * dsp_exp(-t / 0.025f) * 1.2f;
    }
    // crisp "thwack" on top
    add_noise(o, n, sr, 0.0f, 0.9f, 0.0003f, 0.0035f, 2600.0f * VARF(0.08f), 1.1f, 0, SEED(0x418));
    return n;
}

static int s_boing(float* o, float sr) {
    int n = (int)(0.42f * sr);
    DspSvf sv = {0};
    float ph = 0;
    float t = -1.0f / sr;
    for (int i = 0; i < n; i++) {
        t += 1.0f / sr;
        float wob = dsp_sin((14.0f + 8.0f * t) * t) * dsp_exp(-t / 0.15f);
        if ((i & 15) == 0) svf_set(&sv, 1200.0f + 500.0f * wob, 4.5f, sr);
        float f = 190.0f * (1.0f + 0.035f * wob);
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
    add_bell(o, n, sr, 0.0f, 1975.5f, 0.6f, 0.05f, 0.4f);
    add_bell(o, n, sr, 0.055f, 2637.0f, 1.0f, 0.22f, 0.45f);
    add_bell(o, n, sr, 0.055f, 2642.0f, 0.3f, 0.18f, 0.0f);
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
    vox(o, n, sr, k, 6, 12, 5.5f, 0.55f, 0x7a7, 0, 950.0f);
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

// ---------------------------------------------------------------- table

typedef struct { SfxFn fn; float sr, gain, rev, duck; uint8_t max_inst, loop, nvar; float vary; } SfxDef;

static const SfxDef k_defs[SFX_COUNT] = {
    //                 fn             rate   gain   rev    duck   inst loop var vary
    [SFX_UI_MOVE]    = {s_ui_move,    48000, 0.355f, 0.03f, 0,     2, 0, 2, 0.02f},
    [SFX_UI_SELECT]  = {s_ui_select,  32000, 0.159f, 0.10f, 0,     2, 0, 1, 0.00f},
    [SFX_UI_BACK]    = {s_ui_back,    32000, 0.179f, 0.08f, 0,     2, 0, 1, 0.00f},
    [SFX_UI_ERROR]   = {s_ui_error,   32000, 0.188f, 0.04f, 0,     2, 0, 1, 0.00f},
    [SFX_UI_TOGGLE]  = {s_ui_toggle,  48000, 0.596f, 0.04f, 0,     2, 0, 1, 0.02f},
    [SFX_COUNT_BEEP] = {s_count_beep, 32000, 0.151f, 0.10f, 0.15f, 2, 0, 1, 0.00f},
    [SFX_COUNT_GO]   = {s_count_go,   32000, 0.152f, 0.15f, 0.35f, 2, 0, 1, 0.00f},
    [SFX_WHISTLE]    = {s_whistle,    24000, 0.131f, 0.14f, 0.30f, 2, 0, 1, 0.00f},
    [SFX_TICK]       = {s_tick,       48000, 0.783f, 0.06f, 0,     2, 0, 2, 0.00f},
    [SFX_TIMEUP]     = {s_timeup,     24000, 0.382f, 0.14f, 0.50f, 1, 0, 1, 0.00f},
    [SFX_FANFARE]    = {s_fanfare,    24000, 0.342f, 0.18f, 0.55f, 1, 0, 1, 0.00f},
    [SFX_SPARKLE]    = {s_sparkle,    32000, 0.095f, 0.28f, 0,     3, 0, 1, 0.03f},
    [SFX_CHEER]      = {s_cheer,      24000, 0.308f, 0.10f, 0.30f, 2, 0, 1, 0.00f},
    [SFX_AWW]        = {s_aww,        24000, 0.211f, 0.10f, 0.30f, 2, 0, 1, 0.00f},
    [SFX_POP]        = {s_pop,        32000, 0.319f, 0.08f, 0,     4, 0, 3, 0.05f},
    [SFX_SPLAT]      = {s_splat,      32000, 0.794f, 0.08f, 0,     4, 0, 2, 0.05f},
    [SFX_THROW]      = {s_throw,      32000, 0.290f, 0.05f, 0,     4, 0, 2, 0.05f},
    [SFX_HIT]        = {s_hit,        32000, 0.516f, 0.06f, 0,     4, 0, 2, 0.04f},
    [SFX_BOING]      = {s_boing,      32000, 0.394f, 0.08f, 0,     3, 0, 1, 0.03f},
    [SFX_SPLASH]     = {s_splash,     32000, 0.534f, 0.12f, 0,     3, 0, 1, 0.05f},
    [SFX_DASH]       = {s_dash,       32000, 0.523f, 0.05f, 0,     4, 0, 2, 0.04f},
    [SFX_BUMP]       = {s_bump,       24000, 0.517f, 0.06f, 0,     4, 0, 3, 0.05f},
    [SFX_COIN]       = {s_coin,       32000, 0.164f, 0.12f, 0,     3, 0, 1, 0.01f},
    [SFX_COMBO]      = {s_combo,      32000, 0.174f, 0.18f, 0,     2, 0, 1, 0.00f},
    [SFX_RING]       = {s_ring,       32000, 0.214f, 0.28f, 0,     3, 0, 1, 0.00f},
    [SFX_BOOST]      = {s_boost,      24000, 0.261f, 0.10f, 0,     3, 0, 1, 0.00f},
    [SFX_FALL]       = {s_fall,       24000, 0.068f, 0.10f, 0,     3, 0, 1, 0.00f},
    [SFX_STEP]       = {s_step,       24000, 0.425f, 0.02f, 0,     4, 0, 3, 0.06f},
    [SFX_JUMP]       = {s_jump,       32000, 0.275f, 0.05f, 0,     4, 0, 2, 0.03f},
    [SFX_LAND]       = {s_land,       24000, 0.485f, 0.04f, 0,     4, 0, 3, 0.05f},
    [SFX_BREAK]      = {s_break,      32000, 0.914f, 0.10f, 0,     3, 0, 1, 0.05f},
    [SFX_WIND]       = {s_wind,       24000, 0.108f, 0.00f, 0,     4, 1, 1, 0.00f},
    [SFX_VOICE_YAY]  = {s_v_yay,      24000, 0.294f, 0.08f, 0,     4, 0, 1, 0.02f},
    [SFX_VOICE_OOF]  = {s_v_oof,      24000, 0.380f, 0.06f, 0,     4, 0, 1, 0.02f},
    [SFX_VOICE_HUH]  = {s_v_huh,      24000, 0.228f, 0.08f, 0,     4, 0, 1, 0.02f},
    [SFX_VOICE_HMM]  = {s_v_hmm,      24000, 0.173f, 0.08f, 0,     4, 0, 1, 0.02f},
};

static AudSfx s_sfx[SFX_COUNT];

void aud_sfx_reset_round_robin(void) {
    for (int i = 0; i < SFX_COUNT; i++) s_sfx[i].last_var = 0xff;
}

const AudSfx* aud_sfx_get(int id) {
    if (id < 0 || id >= SFX_COUNT) return NULL;
    return &s_sfx[id];
}

void aud_sfx_init(float* scratch, int scratch_len) {
    for (int i = 0; i < SFX_COUNT; i++) {
        const SfxDef* d = &k_defs[i];
        // ids without a recipe yet stay silent instead of calling a null generator
        if (!d->fn) { memset(&s_sfx[i], 0, sizeof s_sfx[i]); s_sfx[i].last_var = 0xff; continue; }
        float sc = 0;
        int nv = d->nvar < 1 ? 1 : d->nvar > AUD_SFX_VARS ? AUD_SFX_VARS : d->nvar;
        for (int v = 0; v < nv; v++) {
            s_var = v;
            int clear = (int)(2.2f * d->sr);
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
        if (g_aud_prof) { char nm[8] = {'s', 'f', 'x', (char)('0' + i / 10), (char)('0' + i % 10), 0}; g_aud_prof(nm); }
    }
}
