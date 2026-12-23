// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// runtime engine: command ring, sequencer playback, voice mixing, fx and master.
// voices mix in fixed point (s16 samples, q14 gains, int32 buses) because int->float
// conversions are expensive on the 750; fx and the master run in float at the end.
#include "audio_engine.h"
void dsp_tables_init(void);
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define BLK AUD_BLOCK
#define BUS_ONE 131072.0f             // bus scale: 1.0 == 2^17
#define G_ONE   4194304.0f            // voice gains are q22

// ---------------------------------------------------------------- command ring (spsc)

enum { C_SFX_PLAY, C_SFX_STOP, C_SFX_LOOP, C_SFX_SET, C_MUS_PLAY, C_MUS_STOP, C_MUS_TEMPO, C_VOLUME, C_AMB, C_AMB_VOL,
       C_MUS_LAYER, C_MUS_PAUSE, C_MUS_COUNT, C_MUS_FINISH, C_MUS_RUSH };
// a held song stops where it is (beat clock included) and its voices fade out; release picks up there
static int s_mus_held;
static float s_mus_hold_g = 1.0f;
typedef struct { uint8_t op, id; int16_t pad; int32_t h; float a, b, c; uint32_t t; } Cmd;   // t: issue time, us
// one-shots start exactly one buffer after they were asked for, never on whichever block the next
// render happens to begin with: a constant latency the ear and a rhythm game can trust
typedef struct { int id; float vol, pitch, pan; int32_t h; int at; } Pend;
#define NPEND 32
static Pend s_pend[NPEND];
static int s_npend;
static uint32_t s_render_us, s_prev_render_us;
static int s_land_at = -1;     // frames into this buffer where a counted-in theme lands
#define CMDQ 512
static Cmd s_q[CMDQ];
static volatile uint32_t s_qw, s_qr;

// ---------------------------------------------------------------- state

enum { ST_FREE, ST_ATK, ST_DEC, ST_REL, ST_KILL };
enum { OWN_P0, OWN_P1, OWN_SFX, OWN_DBG, OWN_AMB };

typedef struct {
    const int16_t* d;
    uint32_t end, llen;
    uint8_t loop, stage, owner, part, note, hold, first, sfx;
    int8_t choke;
    uint8_t dual;              // unison: a second read head, detuned, summed in the same voice
    uint8_t half;              // rendered at 24 khz into the h_* buses
    uint32_t fade_at;          // one-shot of a loop sample: start the fade-out here (fixed point)
    uint32_t pos, step, pos2, step2;   // 18.14 fixed point
    float det2;
    float ratio, ratio_target, glide_k;
    float vib_depth, vib_rate, vib_ph, vib_delay, age_s;
    float env, atk_inc, dec_k, sus, rel_k;
    float ring_env, ring_k;
    float amp;                 // velocity * patch/drum/sfx gain
    float pl, pr, rev, dly;
    float pan, trem_depth, trem_rate, trem_ph;
    uint8_t trem_pan;
    int32_t gl, gr, grv, gdl;  // q22, value at the start of the next block
    int delay;
    double off_tick;
    uint32_t serial;
    int32_t handle;
    float uvol;                // sfx user volume (loops update it)
} Voice;

enum { PL_SONG, PL_COUNT, PL_END };
typedef struct {
    const AudSong* song;
    int id, active, mode;
    int32_t run;               // which music_play started it
    double tick, base;
    uint32_t ev, ev_end;
    int land;                  // where the count-in leads
    double left_at;            // where in the song the ending came
    int rush, lift;            // the last stretch is on, and the semitone it adds
    double turn_at;            // the bar line it starts on
    int fill;                  // how much of the fill into that bar has played
    float gain, gain_target, gain_step;
    float tps;                 // ticks per sample at tempo 1
    double next_off;           // earliest pending note-off tick
} Player;

static Voice s_mv[AUD_MAX_MVOICES];
static Voice s_sv[AUD_MAX_SVOICES];
static Voice s_av[AUD_MAX_AVOICES];   // ambience one-shots + the town babble loop
static Player s_pl[2];
static int s_inited;
static uint32_t s_serial;
static float s_tempo = 1.0f, s_tempo_target = 1.0f;
static float s_layer, s_layer_t, s_layer_ask;   // intensity stem crossfade, 0..1
static float s_mvol = 1.0f, s_svol = 1.0f, s_mvol_t = 1.0f, s_svol_t = 1.0f;
// ambience gain stage: its own volume, ducked harder than music under big moments
#define AMB_GAIN 0.302f
static float s_avol = 1.0f, s_avol_t = 1.0f, s_amb_duck = 1.0f;
static int s_cur_amb = AMB_NONE, s_cur_amb_night;
static float s_duck = 1.0f;
static int s_solo = -1;
static AudStats s_stats;
static uint32_t s_rng = 0x2545f491u;

// each aud_render call publishes one beat anchor (frame span -> beat span of the current track).
// the main thread reads them without locks; a per-slot sequence count rejects torn reads
#define NANCH 16
typedef struct { volatile uint32_t seq; uint32_t f0, f1; float b0, b1; int32_t run; } Anchor;
static Anchor s_anch[NANCH];
static volatile uint32_t s_anch_n;
static volatile uint32_t s_frames;
#define LVL_BLKS 75                        // 75 x 64 frames = 100 ms
static uint64_t s_lvl_ring[LVL_BLKS], s_lvl_sum;
static int s_lvl_pos;
static volatile float s_level;

// producer-side state (main thread only)
static int32_t s_next_handle = 1;
static int s_cur_music = MUS_NONE;
static int s_finished;                    // the current song has played its ending
static int32_t s_cur_run;
static volatile int s_music_ready, s_init_done;
static int s_pend_mus = -1;               // a music_play that arrived before the songs existed
static int32_t s_pend_run;
static float* s_scratch;
static volatile uint32_t s_render_count;
static uint32_t s_burst_mark[SFX_COUNT];
static uint8_t s_burst_n[SFX_COUNT];

// buses for one block. pitched music voices mix at 24 khz (h_*) and are upsampled with a
// half-band fir; drums and sfx keep the full 48 khz (b_*) for their air.
#define HBLK (BLK / 2)
static int32_t b_l[BLK], b_r[BLK], b_rv[BLK], b_dl[BLK];
static int32_t h_l[HBLK], h_r[HBLK], h_rv[HBLK], h_dl[HBLK];
static float up_l[HBLK + 12], up_r[HBLK + 12];

// ---------------------------------------------------------------- fx state (24 khz)

#define FX_N (BLK / 2)
#define RV_MAX 3000
#define DL_MAX 12288
static float rv_line[4][RV_MAX];
static int rv_len[4], rv_pos[4];
static float rv_g[4], rv_lp[4];
static float rv_pre[640]; static int rv_pre_pos;
static float rv_ap1[160], rv_ap2[400]; static int rv_ap1p, rv_ap2p;
static float rv_hp_z;
static float dl_l[DL_MAX], dl_r[DL_MAX];
static int dl_w;
static float dl_time = 10800.0f, dl_time_t = 10800.0f, dl_lp_l, dl_lp_r, dl_hp;
static float lim_buf_l[BLK], lim_buf_r[BLK], lim_peak_prev, lim_g = 1.0f;
static float dc_xl, dc_yl, dc_xr, dc_yr;

static inline uint32_t xr(void) {
    uint32_t x = s_rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    s_rng = x;
    return x;
}
static inline float xr01(void) { return (float)(xr() >> 8) * (1.0f / 16777216.0f); }

extern float g_dsp_sin[4097];
static inline float fsin(float ph) {   // phase in cycles, ph >= 0
    ph -= (float)(int)ph;
    return g_dsp_sin[(int)(ph * 4096.0f)];
}

static inline float clampf_(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }

// -ffast-math implies -ffinite-math-only, which lets the compiler fold x == x to true, so
// nan/inf are rejected by looking at the exponent bits instead
static inline int is_finite_bits(float x) {
    union { float f; uint32_t u; } v;
    v.f = x;
    return (v.u & 0x7f800000u) != 0x7f800000u;
}

static void pan_gains(float pan, float* l, float* r) {
    pan = clampf_(pan, -1.0f, 1.0f);
    float a = (pan + 1.0f) * 0.125f;    // equal power: a quarter turn across the field
    *l = fsin(a + 0.25f);               // cos
    *r = fsin(a);                       // sin
}

// ---------------------------------------------------------------- voices

#define FRAC  14
#define FMASK ((1u << FRAC) - 1u)

static inline uint32_t ratio_to_step(float r) {
    if (r < 0) r = 0;
    if (r > 60.0f) r = 60.0f;
    return (uint32_t)(r * (float)(1u << FRAC));
}

static Voice* alloc_voice(Voice* pool, int n, int owner_filter) {
    for (int i = 0; i < n; i++) if (pool[i].stage == ST_FREE) return &pool[i];
    // steal the quietest voice, preferring releasing ones
    Voice* best = NULL;
    float bestv = 1e9f;
    for (int i = 0; i < n; i++) {
        Voice* v = &pool[i];
        if (owner_filter >= 0 && v->owner == OWN_SFX && v->loop) continue;
        // a voice already fading out is the cheapest to cut short
        float lvl = v->env * v->ring_env * v->amp * (v->stage == ST_KILL ? 0.05f : v->stage == ST_REL ? 0.25f : 1.0f);
        if (lvl < bestv) { bestv = lvl; best = v; }
    }
    return best;
}

static void voice_start(Voice* v, const AudSample* s, float ratio, float amp, float pan, float rev, float dly,
                        const AudPatch* pt, int owner, int part, int note, int delay) {
    memset(v, 0, sizeof *v);
    v->d = s->data;
    v->end = s->len;
    v->loop = s->loop;
    v->llen = s->len - s->loop_start;
    v->ratio = v->ratio_target = ratio;
    v->step = ratio_to_step(ratio);
    v->amp = amp;
    v->pan = pan;
    pan_gains(pan, &v->pl, &v->pr);
    v->rev = rev; v->dly = dly;
    v->owner = (uint8_t)owner; v->part = (uint8_t)part; v->note = (uint8_t)note;
    v->delay = delay;
    v->first = 1;
    v->off_tick = -1;
    v->choke = -1;
    v->serial = ++s_serial;
    v->ring_env = 1.0f; v->ring_k = 1.0f;
    v->glide_k = 0;
    const float bs = (float)BLK / (float)AUD_RATE;
    if (pt) {
        v->hold = pt->hold;
        if (pt->atk > 0) { v->stage = ST_ATK; v->env = 0; v->atk_inc = bs / pt->atk; }
        else { v->stage = ST_DEC; v->env = 1.0f; }
        v->sus = pt->sus;
        v->dec_k = pt->dec > 0 ? expf(-bs / pt->dec) : 0;
        if (pt->dec <= 0) v->sus = 1.0f;
        v->rel_k = expf(-bs / (pt->rel > 0.002f ? pt->rel : 0.002f));
        v->vib_depth = pt->vib_depth; v->vib_rate = pt->vib_rate; v->vib_delay = pt->vib_delay;
        v->vib_ph = xr01();
        v->trem_depth = pt->trem_depth; v->trem_rate = pt->trem_rate; v->trem_pan = pt->trem_pan;
        v->trem_ph = xr01();
    } else {
        v->stage = ST_DEC; v->env = 1.0f; v->sus = 1.0f; v->dec_k = 0;
        v->rel_k = expf(-bs / 0.03f);
    }
}

static void voice_kill(Voice* v) {
    if (v->stage == ST_FREE) return;
    v->stage = ST_KILL;
    v->rel_k = expf(-(float)BLK / (0.006f * AUD_RATE));
}

// fixed-point inner loops (s16 x q14 -> int32 bus). gains ramp linearly across the block.
#define WRAP(P, IP)                                                                   \
    if (IP >= end) {                                                                  \
        if (!loop) { done = 1; break; }                                               \
        do { P -= llen << FRAC; IP -= llen; } while (IP >= end);                      \
    }
#define VOICE_LOOP(SENDS)                                                             \
    for (int i = n0; i < nb; i++) {                                                   \
        uint32_t ip = pos >> FRAC;                                                    \
        WRAP(pos, ip)                                                                 \
        int32_t a = d[ip];                                                            \
        int32_t s = a + (((d[ip + 1] - a) * (int32_t)(pos & FMASK)) >> FRAC);         \
        BL[i] += (s * (gl >> 8)) >> 12;                                               \
        BR[i] += (s * (gr >> 8)) >> 12;                                               \
        SENDS                                                                         \
        gl += dgl; gr += dgr;                                                         \
        pos += step;                                                                  \
    }
// unison: two detuned read heads share one envelope, pan and bus write
#define DUAL_LOOP(SENDS)                                                              \
    for (int i = n0; i < nb; i++) {                                                   \
        uint32_t ip = pos >> FRAC, ip2 = pos2 >> FRAC;                                \
        WRAP(pos, ip)                                                                 \
        WRAP(pos2, ip2)                                                               \
        int32_t a = d[ip], a2 = d[ip2];                                               \
        int32_t s = a + (((d[ip + 1] - a) * (int32_t)(pos & FMASK)) >> FRAC)          \
                  + a2 + (((d[ip2 + 1] - a2) * (int32_t)(pos2 & FMASK)) >> FRAC);     \
        BL[i] += (s * (gl >> 8)) >> 12;                                               \
        BR[i] += (s * (gr >> 8)) >> 12;                                               \
        SENDS                                                                         \
        gl += dgl; gr += dgr;                                                         \
        pos += step; pos2 += step2;                                                   \
    }

static int voice_render(Voice* v, float gain_mul) {
    const float bs = (float)BLK / (float)AUD_RATE;
    // envelope to the end of this block
    switch (v->stage) {
        case ST_ATK: v->env += v->atk_inc; if (v->env >= 1.0f) { v->env = 1.0f; v->stage = ST_DEC; } break;
        case ST_DEC: v->env = v->sus + (v->env - v->sus) * v->dec_k; break;
        case ST_REL: case ST_KILL: v->env *= v->rel_k; break;
        default: return 0;
    }
    v->ring_env *= v->ring_k;
    v->age_s += bs;
    if (v->fade_at && v->pos >= v->fade_at && v->stage < ST_REL) {
        v->stage = ST_KILL;
        v->rel_k = expf(-bs / 0.03f);
    }
    float a = v->env * v->ring_env * v->amp * gain_mul;
    int dying = (v->stage >= ST_REL && v->env < 2e-4f) || v->ring_env * v->env < 1.5e-3f;
    // music tails below ~-72 dbfs are inaudible under the mix; stop paying for them
    if (v->owner != OWN_SFX && a < 2.5e-4f && (v->stage >= ST_REL || v->ring_env < 0.6f)) dying = 1;
    if (dying) a = 0;
    if (a > (v->dual ? 0.99f : 1.99f)) a = v->dual ? 0.99f : 1.99f;
    // pitch: glide + vibrato
    if (v->glide_k > 0) v->ratio = v->ratio_target + (v->ratio - v->ratio_target) * v->glide_k;
    float r = v->ratio;
    if (v->vib_depth > 0 && v->age_s > v->vib_delay) {
        v->vib_ph += v->vib_rate * bs;
        if (v->vib_ph >= 1.0f) v->vib_ph -= 1.0f;
        float fade = clampf_((v->age_s - v->vib_delay) * 4.0f, 0, 1);
        r *= 1.0f + v->vib_depth * 0.000578f * fade * fsin(v->vib_ph);
    }
    if (v->half) r *= 2.0f;
    v->step = ratio_to_step(r);
    if (v->dual) v->step2 = ratio_to_step(r * v->det2);
    if (v->trem_depth > 0) {
        v->trem_ph += v->trem_rate * bs;
        if (v->trem_ph >= 1.0f) v->trem_ph -= 1.0f;
        float lfo = fsin(v->trem_ph);
        if (v->trem_pan) pan_gains(v->pan + v->trem_depth * lfo, &v->pl, &v->pr);
        else a *= 1.0f - v->trem_depth * (0.5f + 0.5f * lfo);
    }

    int32_t tgl = (int32_t)(a * v->pl * G_ONE), tgr = (int32_t)(a * v->pr * G_ONE);
    int32_t trv = (int32_t)(a * v->rev * G_ONE), tdl = (int32_t)(a * v->dly * G_ONE);
    int nb = v->half ? HBLK : BLK;
    int32_t *BL = v->half ? h_l : b_l, *BR = v->half ? h_r : b_r;
    int32_t *BRV = v->half ? h_rv : b_rv, *BDL = v->half ? h_dl : b_dl;
    int n0 = v->half ? v->delay >> 1 : v->delay;
    v->delay = 0;
    int cnt = nb - n0;
    if (v->first) {
        v->first = 0;
        if (v->stage != ST_ATK) { v->gl = tgl; v->gr = tgr; v->grv = trv; v->gdl = tdl; }
    }
    int32_t gl = v->gl, gr = v->gr, grv = v->grv, gdl = v->gdl;
    int32_t dgl, dgr, drv, ddl;
    if (n0 == 0) {   // full block: the ramp divide is a shift (no divw on the 750)
        int sh = v->half ? 5 : 6;
        dgl = (tgl - gl) >> sh; dgr = (tgr - gr) >> sh; drv = (trv - grv) >> sh; ddl = (tdl - gdl) >> sh;
    } else {
        dgl = (tgl - gl) / cnt; dgr = (tgr - gr) / cnt; drv = (trv - grv) / cnt; ddl = (tdl - gdl) / cnt;
    }
    const int16_t* d = v->d;
    uint32_t pos = v->pos, step = v->step, pos2 = v->pos2, step2 = v->step2;
    uint32_t end = v->end, llen = v->llen;
    int loop = v->loop, done = 0;
    if (v->dual) {
        if (gdl | tdl) {
            DUAL_LOOP(BRV[i] += (s * (grv >> 8)) >> 12; BDL[i] += (s * (gdl >> 8)) >> 12; grv += drv; gdl += ddl;)
        } else if (grv | trv) {
            DUAL_LOOP(BRV[i] += (s * (grv >> 8)) >> 12; grv += drv;)
        } else {
            DUAL_LOOP((void)0;)
        }
    } else if (gdl | tdl) {
        VOICE_LOOP(BRV[i] += (s * (grv >> 8)) >> 12; BDL[i] += (s * (gdl >> 8)) >> 12; grv += drv; gdl += ddl;)
    } else if (grv | trv) {
        VOICE_LOOP(BRV[i] += (s * (grv >> 8)) >> 12; grv += drv;)
    } else {
        VOICE_LOOP((void)0;)
    }
    v->pos = pos;
    v->pos2 = pos2;
    v->gl = tgl; v->gr = tgr; v->grv = trv; v->gdl = tdl;
    if (done || dying) { v->stage = ST_FREE; return 0; }
    return 1;
}

// ---------------------------------------------------------------- music

static float midi_hz(int n) { return 440.0f * powf(2.0f, (float)(n - 69) / 12.0f); }

static const AudSample* pick_zone(const AudPatch* p, int note) {
    int z = 0;
    for (int i = 0; i < p->nzones; i++) if (note >= p->zone_lo[i]) z = i;
    return p->zone[z];
}

static void music_note(int owner, const AudSong* sg, const AudEvent* e, int offset, double abs_t) {
    const AudPart* part = &sg->part[e->part];
    const AudPatch* pt = &g_aud_patch[part->patch];
    if (s_solo >= 0 && e->part != s_solo) return;
    // a stem that is silent and staying silent costs nothing
    bool stems = owner < 2 && s_pl[owner].mode == PL_SONG;
    if (stems && part->layer == 1 && s_layer < 0.002f && s_layer_t < 0.002f) return;
    if (stems && part->layer == 2 && s_layer > 0.998f && s_layer_t > 0.998f) return;
    float velg = powf((float)e->vel / 127.0f, pt->vel_curve);
    // per-part polyphony cap: fade the oldest voice of this part
    int count = 0;
    Voice* oldest = NULL;
    for (int i = 0; i < AUD_MAX_MVOICES; i++) {
        Voice* v = &s_mv[i];
        if (v->stage == ST_FREE || v->stage == ST_KILL || v->owner != owner || v->part != e->part) continue;
        count++;
        if (!oldest || v->serial < oldest->serial) oldest = v;
    }
    if (part->patch == P_DRUMS) {
        const AudDrum* dr = &g_aud_drum[e->note];
        if (!dr->s) return;
        if (count >= pt->maxpoly && oldest) voice_kill(oldest);
        if (dr->choke >= 0) {
            for (int i = 0; i < AUD_MAX_MVOICES; i++) {
                Voice* v = &s_mv[i];
                if (v->stage != ST_FREE && v->owner == owner && v->part == e->part && v->choke == dr->choke) voice_kill(v);
            }
        }
        Voice* v = alloc_voice(s_mv, AUD_MAX_MVOICES, -1);
        if (!v) return;
        float ratio = dr->pitch * dr->s->rate / (float)AUD_RATE;
        voice_start(v, dr->s, ratio, velg * dr->gain * pt->gain, clampf_(part->pan + dr->pan, -1, 1),
                    part->rev, part->dly, pt, owner, e->part, e->note, offset);
        v->choke = dr->choke;
        v->hold = 1;
        v->half = dr->half;
        return;
    }
    int note = e->note + (owner < 2 ? s_pl[owner].lift : 0);
    float hz = midi_hz(note);
    const AudSample* s = pick_zone(pt, note);
    float ratio = hz / s->root * s->rate / (float)AUD_RATE;
    // mono legato: glide the sounding voice instead of retriggering
    if (part->mono) {
        for (int i = 0; i < AUD_MAX_MVOICES; i++) {
            Voice* v = &s_mv[i];
            if (v->stage != ST_FREE && v->stage < ST_REL && v->owner == owner && v->part == e->part) {
                const AudSample* vs = pick_zone(pt, v->note);
                float rr = hz / vs->root * vs->rate / (float)AUD_RATE;
                v->ratio_target = rr;
                v->glide_k = part->glide > 0 ? expf(-(float)BLK / (part->glide * AUD_RATE)) : 0;
                if (part->glide <= 0) v->ratio = rr;
                v->note = (uint8_t)note;
                v->off_tick = abs_t + e->dur;
                if (owner < 2 && v->off_tick < s_pl[owner].next_off) s_pl[owner].next_off = v->off_tick;
                v->amp = velg * pt->gain;
                return;
            }
        }
    }
    // retriggered percussive notes cut the previous strike of the same pitch
    for (int i = 0; i < AUD_MAX_MVOICES; i++) {
        Voice* v = &s_mv[i];
        if (v->stage != ST_FREE && v->stage != ST_KILL && v->owner == owner && v->part == e->part && v->note == note && pt->hold) voice_kill(v);
    }
    if (count >= pt->maxpoly && oldest) voice_kill(oldest);
    float ring_k = 1.0f;
    if (pt->ring > 0) {
        float ring = pt->ring * powf(pt->ring_ref / hz, pt->ring_kt);
        ring_k = expf(-(float)BLK / (ring * AUD_RATE));
    }
    Voice* v = alloc_voice(s_mv, AUD_MAX_MVOICES, -1);
    if (!v) return;
    int uni = pt->unison > 1 && s->loop;
    // unison patches spread their chord tones across the field (per pitch class, stable)
    float pan = part->pan + (uni ? (float)((e->note * 7) % 12) * (0.7f / 11.0f) - 0.35f : 0);
    float det = uni ? powf(2.0f, pt->detune / 2400.0f) : 1.0f;
    voice_start(v, s, ratio / det, velg * pt->gain * (uni ? 0.62f : 1.0f), pan, part->rev, part->dly, pt, owner, e->part, note, offset);
    if (uni) {
        // second head detuned up and started mid-loop so the pair never nulls
        v->dual = 1;
        v->det2 = det * det;
        v->step2 = ratio_to_step(v->ratio * v->det2);
        v->pos2 = (s->loop_start + (uint32_t)(xr01() * (float)v->llen)) << FRAC;
    }
    v->half = 1;
    v->ring_k = ring_k;
    v->off_tick = pt->hold ? -1 : abs_t + e->dur;
    if (owner < 2 && v->off_tick >= 0 && v->off_tick < s_pl[owner].next_off) s_pl[owner].next_off = v->off_tick;
}

static void mus_land(int off);
static void player_break(int pi, float secs);

#define RUSH_TEMPO 1.12f
// four toms and a crash, in sixteenths up to and on the bar line
static const struct { int8_t at; uint8_t drum, vel; } k_fill[] = {
    {-4, DR_TOM_HI, 88}, {-3, DR_TOM_HI, 96}, {-2, DR_TOM_LO, 106}, {-1, DR_TOM_LO, 118}, {0, DR_KICK, 120}, {0, DR_CRASH, 112},
};
#define NFILL (int)(sizeof k_fill / sizeof k_fill[0])

// the fill leads into the bar line, and there the song turns: faster, a semitone up, everything playing
static void rush_block(int pi, double t0, double t1, double tps) {
    Player* p = &s_pl[pi];
    int part = 0;
    while (part < p->song->nparts - 1 && p->song->part[part].patch != P_DRUMS) part++;
    if (!p->lift && p->turn_at < t1) {
        player_break(pi, 0.05f);
        p->lift = 1;
        s_tempo_target = RUSH_TEMPO;
        s_layer = s_layer_t = 1.0f;
    }
    for (; p->fill < NFILL; p->fill++) {
        double at = p->turn_at + k_fill[p->fill].at * (AUD_PPQ / 4);
        if (at >= t1) break;
        AudEvent e = {.part = (uint8_t)part, .note = k_fill[p->fill].drum, .vel = k_fill[p->fill].vel, .dur = 24};
        if (at >= t0) music_note(pi, p->song, &e, (int)((at - t0) / tps), at);
    }
}

static void player_block(int pi) {
    Player* p = &s_pl[pi];
    if (!p->active) return;
    const AudSong* sg = p->song;
    double tps = (double)p->tps * s_tempo;
    double t0 = p->tick, t1 = t0 + tps * BLK;
    if (p->rush && p->mode == PL_SONG && p->fill < NFILL) rush_block(pi, t0, t1, tps);
    // note-offs (the scan only runs when the earliest pending note-off falls in this block)
    if (p->next_off < t1) {
        double nxt = 1e300;
        for (int i = 0; i < AUD_MAX_MVOICES; i++) {
            Voice* v = &s_mv[i];
            if (v->owner != pi || v->stage == ST_FREE || v->stage >= ST_REL || v->off_tick < 0) continue;
            if (v->off_tick < t1) v->stage = ST_REL;
            else if (v->off_tick < nxt) nxt = v->off_tick;
        }
        p->next_off = nxt;
    }
    if (p->gain_target > 0 || p->gain > 0.001f) {
        for (int guard = 0; guard < 4096; guard++) {
            if (p->ev >= p->ev_end) {
                if (p->mode != PL_SONG || sg->loop_t1 <= sg->loop_t0) break;
                p->base += (double)(sg->loop_t1 - sg->loop_t0);
                p->ev = sg->loop_ev;
                continue;
            }
            const AudEvent* e = &sg->ev[p->ev];
            double at = p->base + (double)e->t;
            if (at >= t1) break;
            int off = at > t0 ? (int)((at - t0) / tps) : 0;
            if (off >= BLK) off = BLK - 1;
            music_note(pi, sg, e, off, at);
            p->ev++;
        }
    }
    p->tick = t1;
    // a countdown that never reached its go must not leave the match without music
    if (p->mode == PL_COUNT && t1 > sg->count_t1 + 4.0 * AUD_PPQ) mus_land(0);
    // fades
    if (p->gain != p->gain_target) {
        if (p->gain < p->gain_target) { p->gain += p->gain_step; if (p->gain > p->gain_target) p->gain = p->gain_target; }
        else { p->gain -= p->gain_step; if (p->gain < p->gain_target) p->gain = p->gain_target; }
    }
    if (p->gain <= 0 && p->gain_target <= 0) {
        p->active = 0;
        for (int i = 0; i < AUD_MAX_MVOICES; i++) if (s_mv[i].owner == pi && s_mv[i].stage != ST_FREE) voice_kill(&s_mv[i]);
    }
}

static uint8_t s_heard[MUS_COUNT];

static float song_tps(float bpm) { return bpm * (float)AUD_PPQ / (60.0f * (float)AUD_RATE); }

// starts at full level, after `gap` seconds that leave the last song room to go
static void player_start(int pi, int id, float gap) {
    Player* p = &s_pl[pi];
    const AudSong* sg = aud_song_get(id);
    for (int i = 0; i < AUD_MAX_MVOICES; i++) if (s_mv[i].owner == pi && s_mv[i].stage != ST_FREE) voice_kill(&s_mv[i]);
    memset(p, 0, sizeof *p);
    if (!sg) return;
    p->song = sg;
    p->id = id;
    p->active = 1;
    p->tps = song_tps(sg->bpm);
    p->ev_end = sg->nev;
    p->gain = p->gain_target = p->gain_step = 1.0f;
    if (sg->reenter && s_heard[id] && sg->loop_t1 > sg->loop_t0) {
        p->tick = (double)sg->loop_t0;
        p->ev = sg->loop_ev;
    }
    p->tick -= (double)(gap * AUD_RATE * p->tps);
    s_heard[id] = 1;
    // tempo-synced echo for the new song, glided so old repeats don't jump
    float sec = sg->delay_beats * 60.0f / sg->bpm;
    dl_time_t = clampf_(sec * (AUD_RATE / 2), 64.0f, (float)(DL_MAX - 8));
    for (int k = 0; k < 4; k++) rv_g[k] = powf(10.0f, -3.0f * (float)rv_len[k] / (1.55f * sg->rev_size * (AUD_RATE / 2)));
}

static void player_fade(int pi, float secs) {
    Player* p = &s_pl[pi];
    if (!p->active) return;
    p->gain_target = 0;
    p->gain_step = secs > 0.02f ? (float)BLK / (secs * AUD_RATE) * (p->gain > 0 ? p->gain : 1.0f) : 0.25f;
}

static void mus_play(int id, int32_t run) {
    int cur = -1;
    for (int i = 0; i < 2; i++) if (s_pl[i].active && s_pl[i].gain_target > 0) cur = i;
    if (cur >= 0 && s_pl[cur].id == id && s_pl[cur].mode != PL_END) { s_pl[cur].run = run; return; }
    // reuse an idle slot, else the quieter fading one
    int slot = -1;
    for (int i = 0; i < 2 && slot < 0; i++) if (!s_pl[i].active) slot = i;
    if (slot < 0) slot = cur >= 0 ? 1 - cur : (s_pl[0].gain < s_pl[1].gain ? 0 : 1);
    if (cur >= 0) player_fade(cur, 0.5f);
    player_start(slot, id, cur >= 0 ? 0.3f : 0);
    s_pl[slot].run = run;
    // a new track starts at its written tempo (a match-end speed-up must not leak into results)
    s_tempo = s_tempo_target = 1.0f;
    s_layer_ask = 0;
}

static int cur_player(void) {
    for (int i = 0; i < 2; i++) if (s_pl[i].active && s_pl[i].gain_target > 0) return i;
    return -1;
}

// moves a player elsewhere in its song; notes still held keep their length
static void player_jump(int pi, double tick) {
    Player* p = &s_pl[pi];
    for (int i = 0; i < AUD_MAX_MVOICES; i++)
        if (s_mv[i].stage != ST_FREE && s_mv[i].owner == pi && s_mv[i].off_tick >= 0) s_mv[i].off_tick += tick - p->tick;
    p->next_off += tick - p->tick;
    p->tick = tick;
    p->base = 0;
}

static void player_break(int pi, float secs) {
    for (int i = 0; i < AUD_MAX_MVOICES; i++) {
        Voice* v = &s_mv[i];
        if (v->owner != pi || v->stage == ST_FREE || v->stage == ST_KILL) continue;
        v->stage = ST_REL;
        v->rel_k = expf(-(float)BLK / (secs * AUD_RATE));
    }
}

// the song breaks off and its count-in runs up to the moment, lead seconds on, where the theme lands
static void mus_count_in(float lead, int at) {
    int pi = cur_player();
    if (pi < 0) return;
    Player* p = &s_pl[pi];
    const AudSong* sg = p->song;
    if (p->mode == PL_COUNT || !sg->nland || sg->count_end == sg->count_ev) return;
    // the first count of a match leads to the theme's start, a later round's to wherever it comes round next
    double pos = p->mode == PL_END ? p->left_at : p->tick - p->base;
    p->land = 0;
    for (int i = sg->nland - 1; i > 0 && pos > sg->loop_t0; i--) if (sg->land[i].t > pos) p->land = i;
    player_break(pi, 0.07f);
    p->mode = PL_COUNT;
    p->tps = song_tps(AUD_COUNT_BPM);
    p->ev = sg->count_ev;
    p->ev_end = sg->count_end;
    player_jump(pi, (double)sg->count_t1 - ((double)lead * AUD_RATE + at) * p->tps);
    while (p->ev < p->ev_end && sg->ev[p->ev].t < p->tick) p->ev++;
    s_tempo = s_tempo_target = 1.0f;
    s_layer_ask = 0;
    p->rush = p->lift = 0;
}

static void mus_rush(int on) {
    int pi = cur_player();
    if (pi < 0) return;
    Player* p = &s_pl[pi];
    if (p->mode != PL_SONG || p->rush == on) return;
    p->rush = on;
    p->fill = 0;
    p->turn_at = p->base + (floor((p->tick - p->base) / (4 * AUD_PPQ)) + 1) * (4 * AUD_PPQ);
    if (!on) { p->lift = 0; s_tempo_target = 1.0f; }
}

static void mus_finish(int at) {
    int pi = cur_player();
    if (pi < 0 || s_pl[pi].mode == PL_END) return;
    Player* p = &s_pl[pi];
    const AudSong* sg = p->song;
    if (sg->end_end == sg->end_ev) { player_fade(pi, 1.2f); return; }
    p->left_at = p->mode == PL_SONG ? p->tick - p->base : 0;
    player_break(pi, 0.04f);
    p->mode = PL_END;
    p->tps = song_tps(sg->bpm);
    p->ev = sg->end_ev;
    p->ev_end = sg->end_end;
    player_jump(pi, (double)sg->count_t1 - at * (double)p->tps);
    s_tempo = s_tempo_target = 1.0f;
}

static void mus_land(int off) {
    int pi = cur_player();
    if (pi < 0 || s_pl[pi].mode != PL_COUNT) return;
    Player* p = &s_pl[pi];
    const AudSong* sg = p->song;
    p->mode = PL_SONG;
    p->tps = song_tps(sg->bpm);
    p->ev = sg->land[p->land].ev;
    p->ev_end = sg->nev;
    player_jump(pi, (double)sg->land[p->land].t - off * (double)p->tps);
}

// ---------------------------------------------------------------- sfx

static int wrap12(int n) { n %= 12; return n < 0 ? n + 12 : n; }

static uint16_t chord_now(const Player* p, int delay) {
    const AudSong* sg = p->song;
    double t = p->tick - p->base + delay * (double)p->tps * s_tempo, len = (double)(sg->loop_t1 - sg->loop_t0);
    // the player steps over the loop point as soon as the last note is out
    if (p->mode == PL_SONG && p->base > 0 && t < sg->loop_t0) t += len;
    if (p->mode == PL_SONG && len > 0 && t >= sg->loop_t1) t -= len;
    int i = 0;
    while (i + 1 < sg->nchord && sg->chord[i + 1].t <= t) i++;
    uint32_t tones = (uint32_t)sg->chord[i].tones << p->lift;
    return (uint16_t)((tones | tones >> 12) & 0xfff);
}

// how a note sits on a chord: in it, a colour, a leading note, or grinding a semitone above one of its own
static float note_cost(uint16_t tones, int n) {
    if (tones >> n & 1) return 0;
    if (tones >> wrap12(n - 1) & 1) return 3;
    return tones >> wrap12(n + 1) & 1 ? 2 : 1;
}

// a pitched sound moves to where it fits the music: to the allowed step of the song's key, or the
// shift, that costs least against the chord and stays closest to the pitch asked for
static float tuned(const AudSfx* fx, float pitch, int delay, int* var) {
    static const uint16_t steps[] = {
        [TUNE_KEY] = 1 << 0 | 1 << 7, [TUNE_TONIC] = 1 << 0, [TUNE_FIFTH] = 1 << 7,
        [TUNE_MAJOR] = 1 << 0, [TUNE_SCALE] = 1 << 0 | 1 << 5 | 1 << 7, [TUNE_CHORD] = 0xfff,
    };
    int pi = cur_player();
    if (pi < 0) return pitch;
    const Player* p = &s_pl[pi];
    const AudSong* sg = p->song;
    int key = (fx->tune == TUNE_MAJOR || fx->tune == TUNE_SCALE ? sg->major : sg->key) + p->lift;
    uint16_t tones = chord_now(p, delay);
    float want = 12.0f * log2f(pitch), best = 1e9f;
    int mid = (int)floorf(want + 0.5f), shift = mid, reach = fx->tune == TUNE_CHORD ? 3 : 6;
    for (int v = 0; v < fx->nvar; v++) {
        for (int k = mid - reach; k <= mid + reach; k++) {
            if (!(steps[fx->tune] >> wrap12(fx->root + 6 * v + k - key) & 1)) continue;
            float c = 0.22f * fabsf((float)k - want);
            for (int n = 0; n < 12; n++)
                if (fx->notes >> n & 1) c += note_cost(tones, wrap12(n + k)) * (n == fx->root ? 1.0f : 0.6f);
            if (c < best) { best = c; shift = k; *var = v; }
        }
    }
    return powf(2.0f, (float)shift / 12.0f);
}

static void sfx_start(int id, float vol, float pitch, float pan, int32_t handle, int loop, int delay) {
    const AudSfx* fx = aud_sfx_get(id);
    if (!fx || !aud_sfx_ready(id) || !fx->s.data) return;
    // keep at most max_inst copies of the same sound: fade the oldest
    int n = 0;
    Voice* oldest = NULL;
    for (int i = 0; i < AUD_MAX_SVOICES; i++) {
        Voice* v = &s_sv[i];
        if (v->stage == ST_FREE || v->stage == ST_KILL || v->sfx != id || v->loop) continue;
        n++;
        if (!oldest || v->serial < oldest->serial) oldest = v;
    }
    if (!loop && n >= fx->max_inst && oldest) voice_kill(oldest);
    // over the audible cap: fade the quietest one-shot out (6 ms) and use a spare slot, so a
    // busy moment never hard-cuts a voice mid-waveform
    int audible = 0;
    Voice* quiet = NULL;
    float qv = 1e9f;
    for (int i = 0; i < AUD_MAX_SVOICES; i++) {
        Voice* o = &s_sv[i];
        if (o->stage == ST_FREE || o->stage == ST_KILL) continue;
        audible++;
        if (o->loop) continue;
        float lvl = o->env * o->amp * o->uvol;
        if (lvl < qv) { qv = lvl; quiet = o; }
    }
    if (audible >= AUD_SFX_AUDIBLE && quiet) voice_kill(quiet);
    Voice* v = alloc_voice(s_sv, AUD_MAX_SVOICES, 0);
    if (!v) return;
    const AudSample* smp = &fx->s;
    int var = 0;
    float p = pitch, g = fx->gain;
    if (fx->tune && !loop) {
        p = tuned(fx, pitch, delay, &var);
        smp = &fx->var[var];
    } else if (fx->nvar > 1) {
        // round robin without immediate repeats
        var = (int)(xr() % (uint32_t)fx->nvar);
        if (var == fx->last_var) var = (var + 1) % fx->nvar;
        ((AudSfx*)fx)->last_var = (uint8_t)var;
        smp = &fx->var[var];
    }
    if (fx->vary > 0 && !loop) {
        p *= 1.0f + fx->vary * (xr01() * 2.0f - 1.0f);
        g *= 1.0f + 0.12f * (xr01() * 2.0f - 1.0f);
    }
    voice_start(v, smp, p * smp->rate / (float)AUD_RATE, g, pan, fx->rev, 0, NULL, OWN_SFX, 0, 0, delay);
    v->half = smp->rate <= 24000.0f;
    if (!loop && v->loop) {
        // sfx_play is fire-and-forget: a loop sample (wind) plays once and fades out at its end
        v->loop = 0;
        uint32_t tail = (uint32_t)(0.12f * smp->rate);
        v->fade_at = (smp->len > tail ? smp->len - tail : 0) << FRAC;
        if (!v->fade_at) v->fade_at = 1;
    }
    v->sfx = (uint8_t)id;
    v->handle = handle;
    v->uvol = vol;
    v->ratio_target = v->ratio;
    v->hold = 1;
    if (loop) {
        // loops fade in so a sudden start never clicks
        v->stage = ST_ATK; v->env = 0; v->atk_inc = (float)BLK / (0.03f * AUD_RATE); v->sus = 1.0f;
    }
}

// ambience one-shots (and the babble loop) from the director, in their own small pool
void aud_amb_spawn(int id, float gain, float pitch, float pan, int slot, int loop) {
    const AudSfx* fx = aud_sfx_get(id);
    if (!fx || !aud_sfx_ready(id) || !fx->s.data || !fx->s.len) return;
    Voice* v = NULL;
    for (int i = 0; i < AUD_MAX_AVOICES && !v; i++) if (s_av[i].stage == ST_FREE) v = &s_av[i];
    if (!v) {
        // steal the quietest non-loop one-shot (ambience detail is the first thing to give way)
        float qv = 1e9f;
        for (int i = 0; i < AUD_MAX_AVOICES; i++) {
            Voice* o = &s_av[i];
            if (o->loop) continue;
            float lvl = o->env * o->amp * o->uvol * (o->stage == ST_KILL ? 0.05f : 1.0f);
            if (lvl < qv) { qv = lvl; v = o; }
        }
        if (!v) return;
    }
    const AudSample* smp = &fx->s;
    if (fx->nvar > 1) {
        int var = (int)(xr() % (uint32_t)fx->nvar);
        if (var == fx->last_var) var = (var + 1) % fx->nvar;
        ((AudSfx*)fx)->last_var = (uint8_t)var;
        smp = &fx->var[var];
    }
    float p = clampf_(pitch, 0.25f, 4.0f) * (fx->vary > 0 ? 1.0f + fx->vary * (xr01() * 2.0f - 1.0f) : 1.0f);
    voice_start(v, smp, p * smp->rate / (float)AUD_RATE, fx->gain, clampf_(pan, -1, 1), fx->rev, 0, NULL, OWN_AMB, slot, 0, 0);
    v->half = smp->rate <= 24000.0f;
    v->sfx = (uint8_t)id;
    v->uvol = clampf_(gain, 0, 2);
    v->hold = 1;
    if (!loop && v->loop) {
        v->loop = 0;
        uint32_t tail = (uint32_t)(0.12f * smp->rate);
        v->fade_at = (smp->len > tail ? smp->len - tail : 0) << FRAC;
        if (!v->fade_at) v->fade_at = 1;
    }
    if (loop) { v->stage = ST_ATK; v->env = 0; v->atk_inc = (float)BLK / (0.5f * AUD_RATE); v->sus = 1.0f; }
}

void aud_amb_kill_slot(int slot) {
    for (int i = 0; i < AUD_MAX_AVOICES; i++)
        if (s_av[i].stage != ST_FREE && s_av[i].part == (uint8_t)slot) voice_kill(&s_av[i]);
}

static Voice* sfx_find(int32_t h) {
    if (h <= 0) return NULL;
    for (int i = 0; i < AUD_MAX_SVOICES; i++) if (s_sv[i].stage != ST_FREE && s_sv[i].handle == h) return &s_sv[i];
    return NULL;
}

// ---------------------------------------------------------------- command processing

// how far into this buffer a call lands: one buffer after the moment it was made
static int cmd_at(uint32_t t) {
    uint32_t dt = t - s_prev_render_us;
    int at = (t && s_prev_render_us && dt < 1000000u) ? (int)((uint64_t)dt * AUD_RATE / 1000000u) : 0;
    return at > 4095 ? 4095 : at;   // later than this buffer: it starts in the last block
}

static void process_commands(void) {
    uint32_t w = s_qw;
    __sync_synchronize();
    while (s_qr != w) {
        Cmd c = s_q[s_qr % CMDQ];
        __sync_synchronize();
        s_qr++;
        switch (c.op) {
            case C_SFX_PLAY: {
                int at = cmd_at(c.t);
                if (s_npend < NPEND) s_pend[s_npend++] = (Pend){c.id, c.a, c.b, c.c, c.h, at};
                else sfx_start(c.id, c.a, c.b, c.c, c.h, 0, 0);
                break;
            }
            case C_SFX_LOOP: sfx_start(c.id, c.a, c.b, 0, c.h, 1, 0); break;
            case C_SFX_STOP: { Voice* v = sfx_find(c.h); if (v) { v->stage = ST_KILL; v->rel_k = expf(-(float)BLK / (0.02f * AUD_RATE)); } break; }
            case C_SFX_SET: {
                Voice* v = sfx_find(c.h);
                if (v) {
                    v->uvol = c.a;
                    const AudSfx* fx = aud_sfx_get(v->sfx);
                    v->ratio_target = c.b * fx->s.rate / (float)AUD_RATE;
                    v->glide_k = expf(-(float)BLK / (0.03f * AUD_RATE));
                    v->pan = c.c;
                    pan_gains(c.c, &v->pl, &v->pr);
                }
                break;
            }
            case C_MUS_PLAY:
                if (!s_music_ready) { s_pend_mus = c.id; s_pend_run = c.h; }
                else mus_play(c.id, c.h);
                break;
            case C_MUS_STOP:
                s_pend_mus = -1;
                for (int i = 0; i < 2; i++) player_fade(i, c.a);
                break;
            case C_MUS_TEMPO: s_tempo_target = clampf_(c.a, 0.25f, 4.0f); break;
            case C_MUS_LAYER: s_layer_ask = clampf_(c.a, 0, 1); break;
            case C_MUS_PAUSE: s_mus_held = c.a > 0.5f; break;
            case C_MUS_COUNT:
                if (c.a > 0) mus_count_in(c.a, cmd_at(c.t));
                else s_land_at = cmd_at(c.t);
                break;
            case C_MUS_FINISH: mus_finish(cmd_at(c.t)); break;
            case C_MUS_RUSH: mus_rush(c.id); break;
            case C_VOLUME: s_mvol_t = clampf_(c.a, 0, 1); s_svol_t = clampf_(c.b, 0, 1); break;
            case C_AMB: aud_amb_set(c.id == 0xff ? AMB_NONE : (int)c.id, c.h); break;
            case C_AMB_VOL: s_avol_t = clampf_(c.a, 0, 1); break;
        }
    }
}

// ---------------------------------------------------------------- fx + master

static void fx_block(float* outl, float* outr) {
    const float sc = 1.0f / BUS_ONE;
    // the echo time glides per block when a new song changes tempo (tape-style)
    dl_time += (dl_time_t - dl_time) * 0.012f;
    int doff = (int)dl_time;
    for (int i = 0; i < FX_N; i++) {
        float rin = (float)(((b_rv[2 * i] + b_rv[2 * i + 1]) >> 1) + h_rv[i]) * sc;
        float din = (float)(((b_dl[2 * i] + b_dl[2 * i + 1]) >> 1) + h_dl[i]) * sc;
        // reverb: highpassed input, predelay, two diffusers, 4-line fdn with damping
        rv_hp_z += 0.035f * (rin - rv_hp_z);
        rin -= rv_hp_z;
        float pre = rv_pre[rv_pre_pos];
        rv_pre[rv_pre_pos] = rin;
        if (++rv_pre_pos >= 600) rv_pre_pos = 0;
        float d1 = rv_ap1[rv_ap1p], v1 = pre + 0.62f * d1;
        rv_ap1[rv_ap1p] = v1; if (++rv_ap1p >= 142) rv_ap1p = 0;
        float x = d1 - 0.62f * v1;
        float d2 = rv_ap2[rv_ap2p], v2 = x + 0.6f * d2;
        rv_ap2[rv_ap2p] = v2; if (++rv_ap2p >= 377) rv_ap2p = 0;
        x = d2 - 0.6f * v2;
        float o[4];
        for (int k = 0; k < 4; k++) {
            float y = rv_line[k][rv_pos[k]];
            rv_lp[k] += 0.42f * (y - rv_lp[k]);
            o[k] = rv_lp[k];
        }
        float s1 = o[0] + o[1], s2 = o[0] - o[1], s3 = o[2] + o[3], s4 = o[2] - o[3];
        float m0 = 0.5f * (s1 + s3), m1 = 0.5f * (s2 + s4), m2 = 0.5f * (s1 - s3), m3 = 0.5f * (s2 - s4);
        rv_line[0][rv_pos[0]] = x + m0 * rv_g[0];
        rv_line[1][rv_pos[1]] = -x + m1 * rv_g[1];
        rv_line[2][rv_pos[2]] = x + m2 * rv_g[2];
        rv_line[3][rv_pos[3]] = -x + m3 * rv_g[3];
        for (int k = 0; k < 4; k++) if (++rv_pos[k] >= rv_len[k]) rv_pos[k] = 0;
        float rl = o[0] + 0.6f * o[2], rr = o[1] + 0.6f * o[3];
        // ping-pong echo with a darkening, thinning feedback path
        int ri = dl_w - doff;
        if (ri < 0) ri += DL_MAX;
        float el = dl_l[ri], er = dl_r[ri];
        dl_lp_l += 0.45f * (el - dl_lp_l);
        dl_lp_r += 0.45f * (er - dl_lp_r);
        dl_hp += 0.02f * (dl_lp_r - dl_hp);
        dl_l[dl_w] = din + (dl_lp_r - dl_hp) * 0.42f;
        dl_r[dl_w] = dl_lp_l;
        if (++dl_w >= DL_MAX) dl_w = 0;
        outl[i] = rl * 0.55f + el * 0.8f;
        outr[i] = rr * 0.55f + er * 0.8f;
    }
}

#define LIM_THR 0.891f

static void master_block(int16_t* out) {
    const float sc = 1.0f / BUS_ONE;
    float l[BLK], r[BLK];
    float* fl = up_l + 12;
    float* fr = up_r + 12;
    fx_block(fl, fr);
    // 24 khz domain (pitched music + fx returns) -> 48 khz: even outputs are the samples,
    // odd outputs the half-band interpolation (6 taps a side, 0.25 ms latency)
    static const float hb[6] = {0.6196968f, -0.1660427f, 0.0629404f, -0.021035f, 0.0048436f, -0.0003432f};
    for (int i = 0; i < HBLK; i++) {
        // dc blocker (~6 hz) on the 24 khz path, where the sustained material lives
        float xl = fl[i] + (float)h_l[i] * sc, xr = fr[i] + (float)h_r[i] * sc;
        fl[i] = xl - dc_xl + 0.9984f * dc_yl; dc_xl = xl; dc_yl = fl[i];
        fr[i] = xr - dc_xr + 0.9984f * dc_yr; dc_xr = xr; dc_yr = fr[i];
    }
    for (int m = 0; m < HBLK; m++) {
        const float* pl = up_l + m + 6;
        const float* pr = up_r + m + 6;
        float ol = hb[0] * (pl[0] + pl[1]) + hb[1] * (pl[-1] + pl[2]) + hb[2] * (pl[-2] + pl[3])
                 + hb[3] * (pl[-3] + pl[4]) + hb[4] * (pl[-4] + pl[5]) + hb[5] * (pl[-5] + pl[6]);
        float or_ = hb[0] * (pr[0] + pr[1]) + hb[1] * (pr[-1] + pr[2]) + hb[2] * (pr[-2] + pr[3])
                  + hb[3] * (pr[-3] + pr[4]) + hb[4] * (pr[-4] + pr[5]) + hb[5] * (pr[-5] + pr[6]);
        l[2 * m] = pl[0]; r[2 * m] = pr[0];
        l[2 * m + 1] = ol; r[2 * m + 1] = or_;
    }
    memmove(up_l, up_l + HBLK, sizeof(float) * 12);
    memmove(up_r, up_r + HBLK, sizeof(float) * 12);
    float peak = 0, sum = 0;
    for (int i = 0; i < BLK; i++) {
        float yl = (float)b_l[i] * sc + l[i];
        float yr = (float)b_r[i] * sc + r[i];
        l[i] = yl; r[i] = yr;
        float a = fabsf(yl), b = fabsf(yr);
        sum += a + b;
        if (a > peak) peak = a;
        if (b > peak) peak = b;
    }
    if (!is_finite_bits(sum) || sum > 1e6f) {
        // never expected (inputs are sanitised); if it happens, mute the block and clear the
        // recursive fx state so one bad value can't ring forever
        s_stats.nan_blocks++;
        memset(l, 0, sizeof l); memset(r, 0, sizeof r);
        memset(rv_line, 0, sizeof rv_line); memset(rv_pre, 0, sizeof rv_pre);
        memset(rv_ap1, 0, sizeof rv_ap1); memset(rv_ap2, 0, sizeof rv_ap2);
        memset(rv_lp, 0, sizeof rv_lp); rv_hp_z = 0;
        memset(dl_l, 0, sizeof dl_l); memset(dl_r, 0, sizeof dl_r);
        dl_lp_l = dl_lp_r = dl_hp = 0;
        memset(up_l, 0, sizeof up_l); memset(up_r, 0, sizeof up_r);
        dc_xl = dc_yl = dc_xr = dc_yr = 0;
        peak = 0;
    }
    // look-ahead limiter: the previous block is emitted now with a gain ramp that already
    // satisfies both its own peak and the peak of the block we just computed
    float need_prev = lim_peak_prev > LIM_THR ? LIM_THR / lim_peak_prev : 1.0f;
    float need_next = peak > LIM_THR ? LIM_THR / peak : 1.0f;
    float g_rel = lim_g + (1.0f - lim_g) * 0.0085f;
    float g_end = g_rel;
    if (need_prev < g_end) g_end = need_prev;
    if (need_next < g_end) g_end = need_next;
    float g = lim_g, dg = (g_end - lim_g) / (float)BLK;
    if (g_end < s_stats.limiter_min_gain) s_stats.limiter_min_gain = g_end;
    for (int i = 0; i < BLK; i++) {
        // the look-ahead gain keeps |x| <= 0.891; the clamp below is only a safety net
        float ol = lim_buf_l[i] * g, or_ = lim_buf_r[i] * g;
        g += dg;
        int il = (int)(ol * 32767.0f);
        int ir = (int)(or_ * 32767.0f);
        out[2 * i] = (int16_t)(il > 32767 ? 32767 : il < -32768 ? -32768 : il);
        out[2 * i + 1] = (int16_t)(ir > 32767 ? 32767 : ir < -32768 ? -32768 : ir);
        lim_buf_l[i] = l[i];
        lim_buf_r[i] = r[i];
    }
    lim_g = g_end;
    lim_peak_prev = peak;
}

static void render_block(int16_t* out) {
    const float bs = (float)BLK / (float)AUD_RATE;
    memset(b_l, 0, sizeof b_l); memset(b_r, 0, sizeof b_r);
    memset(b_rv, 0, sizeof b_rv); memset(b_dl, 0, sizeof b_dl);
    memset(h_l, 0, sizeof h_l); memset(h_r, 0, sizeof h_r);
    memset(h_rv, 0, sizeof h_rv); memset(h_dl, 0, sizeof h_dl);
    s_tempo += (s_tempo_target - s_tempo) * (1.0f - expf(-bs / 0.25f));
    // stems move linearly over ~0.7 s and crossfade at equal power
    int cp = cur_player();
    s_layer_t = cp >= 0 && s_pl[cp].lift ? 1.0f : s_layer_ask;
    if (s_layer != s_layer_t) {
        float st = bs / 0.7f;
        s_layer = s_layer < s_layer_t ? fminf(s_layer + st, s_layer_t) : fmaxf(s_layer - st, s_layer_t);
    }
    float lay[3] = {1.0f, sinf(s_layer * 1.5707963f), cosf(s_layer * 1.5707963f)};
    s_mvol += (s_mvol_t - s_mvol) * 0.2f;
    s_svol += (s_svol_t - s_svol) * 0.2f;
    s_mus_hold_g += ((s_mus_held ? 0.0f : 1.0f) - s_mus_hold_g) * 0.25f;
    if (!s_mus_held) {
        player_block(0);
        player_block(1);
    }
    // music ducks under big moments (fanfare, horn, crowd)
    float duck = 0;
    for (int i = 0; i < AUD_MAX_SVOICES; i++) {
        const Voice* v = &s_sv[i];
        if (v->stage == ST_FREE || v->stage >= ST_REL) continue;
        const AudSfx* fx = aud_sfx_get(v->sfx);
        float dd = fx->duck * clampf_(v->uvol, 0, 1);
        if (dd > duck) duck = dd;
    }
    float dt = 1.0f - duck;
    s_duck += (dt - s_duck) * (dt < s_duck ? 0.35f : 0.012f);
    float adt = clampf_(1.0f - 1.6f * duck, 0.15f, 1.0f);
    s_amb_duck += (adt - s_amb_duck) * (adt < s_amb_duck ? 0.3f : 0.008f);
    s_avol += (s_avol_t - s_avol) * 0.05f;
    int nm = 0, ns = 0;
    float pg[2][AUD_MAX_PARTS];
    for (int p = 0; p < 2; p++) {
        const AudSong* sg = s_pl[p].song;
        for (int k = 0; k < AUD_MAX_PARTS; k++)
            pg[p][k] = sg && k < sg->nparts ? sg->part[k].vol * sg->gain * s_pl[p].gain * s_mvol * s_mus_hold_g * s_duck
                                                  * (s_pl[p].mode == PL_SONG ? lay[sg->part[k].layer % 3] : 1.0f) : 0;
    }
    for (int i = 0; i < AUD_MAX_MVOICES; i++) {
        Voice* v = &s_mv[i];
        if (v->stage == ST_FREE) continue;
        float g = 1.0f;
        if (v->owner == OWN_DBG) {
            if (v->off_tick >= 0 && v->stage < ST_REL) { v->off_tick -= BLK; if (v->off_tick < 0) v->stage = ST_REL; }
        } else g = pg[v->owner & 1][v->part];
        nm += voice_render(v, g);
    }
    for (int i = 0; i < AUD_MAX_SVOICES; i++) {
        Voice* v = &s_sv[i];
        if (v->stage == ST_FREE) continue;
        ns += voice_render(v, v->uvol * s_svol);
    }
    s_stats.music_voices = nm;
    s_stats.sfx_voices = ns;
    float ag = AMB_GAIN * s_avol * s_svol * s_amb_duck;
    aud_amb_block(h_l, h_r, h_rv, ag);
    int na = 0;
    for (int i = 0; i < AUD_MAX_AVOICES; i++) {
        Voice* v = &s_av[i];
        if (v->stage == ST_FREE) continue;
        na += voice_render(v, v->uvol * ag * aud_amb_slot_gain(v->part));
    }
    s_stats.amb_voices = na;
    s_stats.amb_beds = aud_amb_beds_active();
    if (nm > s_stats.peak_music_voices) s_stats.peak_music_voices = nm;
    if (ns > s_stats.peak_sfx_voices) s_stats.peak_sfx_voices = ns;
    master_block(out);
}

static void level_block(const int16_t* o) {
    int64_t acc = 0;
    for (int i = 0; i < 2 * BLK; i++) acc += (int32_t)o[i] * o[i];
    s_lvl_sum += (uint64_t)acc - s_lvl_ring[s_lvl_pos];
    s_lvl_ring[s_lvl_pos] = (uint64_t)acc;
    if (++s_lvl_pos == LVL_BLKS) s_lvl_pos = 0;
}

void aud_render(int16_t* out, int frames) {
    if (!s_inited) { memset(out, 0, sizeof(int16_t) * 2 * (size_t)frames); return; }
    s_prev_render_us = s_render_us;
    s_render_us = aud_platform_now_us();
    process_commands();
    if (s_pend_mus >= 0 && s_music_ready) { mus_play(s_pend_mus, s_pend_run); s_pend_mus = -1; }
    // commands only land here, so a new track always starts on an anchor boundary at beat 0
    int cp = cur_player();
    Anchor* a = &s_anch[s_anch_n % NANCH];
    a->seq++;
    __sync_synchronize();
    a->f0 = s_frames;
    a->run = cp >= 0 ? s_pl[cp].run : -1;
    a->b0 = cp >= 0 && s_pl[cp].mode == PL_SONG ? (float)(s_pl[cp].tick / AUD_PPQ) : 0;
    int done = 0;
    while (done + BLK <= frames) {
        // one-shots whose moment falls inside this block start there, delayed to the sample
        for (int k = 0; k < s_npend; k++) {
            Pend* q = &s_pend[k];
            if (q->at >= done + BLK && done + BLK < frames) continue;
            sfx_start(q->id, q->vol, q->pitch, q->pan, q->h, 0, q->at > done ? q->at - done : 0);
            s_pend[k--] = s_pend[--s_npend];
        }
        if (s_land_at >= 0 && (s_land_at < done + BLK || done + 2 * BLK > frames)) {
            mus_land(s_land_at > done ? s_land_at - done : 0);
            s_land_at = -1;
        }
        render_block(out + 2 * done);
        level_block(out + 2 * done);
        done += BLK;
    }
    if (done < frames) memset(out + 2 * done, 0, sizeof(int16_t) * 2 * (size_t)(frames - done));
    s_frames += (uint32_t)frames;
    a->f1 = s_frames;
    a->b1 = cp >= 0 && s_pl[cp].mode == PL_SONG ? (float)(s_pl[cp].tick / AUD_PPQ) : 0;
    __sync_synchronize();
    a->seq++;
    s_anch_n++;
    s_level = sqrtf((float)s_lvl_sum / (float)(LVL_BLKS * BLK * 2)) * (1.0f / 32768.0f);
    s_stats.frames_rendered += (uint32_t)frames;
    s_render_count++;
}

// ---------------------------------------------------------------- init

#define SCRATCH_LEN 144000

static void reverb_defaults(void) {
    const int base[4] = {1153, 1399, 1597, 1867};
    for (int k = 0; k < 4; k++) {
        rv_len[k] = base[k];
        rv_g[k] = powf(10.0f, -3.0f * (float)base[k] / (1.55f * (AUD_RATE / 2)));
    }
}

void aud_init_begin(void) {
    if (s_inited) return;
    dsp_tables_init();
    reverb_defaults();
    s_stats.limiter_min_gain = 1.0f;
    s_scratch = (float*)aud_platform_alloc((uint32_t)(sizeof(float) * SCRATCH_LEN));
    s_inited = 1;
}

// the boot splash needs its sparkle and the ui clicks before anything else
static const uint8_t k_first[] = {
    SFX_STING, SFX_SPARKLE, SFX_UI_MOVE, SFX_UI_SELECT, SFX_UI_BACK, SFX_UI_ERROR, SFX_UI_TOGGLE, SFX_UI_WHOOSH,
    SFX_UI_SLIDE, SFX_UI_CAROUSEL, SFX_UI_TYPE, SFX_UI_TOAST, SFX_UI_CONFIRM,
};

void aud_init_work(void) {
    if (s_init_done || !s_scratch) return;
    uint32_t m0 = aud_alloc_total();
    for (unsigned i = 0; i < sizeof k_first; i++) aud_sfx_build(k_first[i], s_scratch, SCRATCH_LEN);
    uint32_t m1 = aud_alloc_total();
    aud_synth_init(s_scratch, SCRATCH_LEN);
    uint32_t m2 = aud_alloc_total();
    aud_songs_init();
    if (g_aud_prof) g_aud_prof("songs");
    uint32_t m3 = aud_alloc_total();
    __sync_synchronize();
    s_music_ready = 1;
    for (int i = 0; i < AUD_SFX_TOTAL; i++) aud_sfx_build(i, s_scratch, SCRATCH_LEN);
    uint32_t m4 = aud_alloc_total();
    aud_platform_free(s_scratch);
    s_scratch = NULL;
    s_stats.mem_samples = m2 - m1;
    s_stats.mem_sfx = (m1 - m0) + (m4 - m3);
    s_stats.mem_songs = m3 - m2;
    s_stats.mem_fx = (uint32_t)(sizeof rv_line + sizeof rv_pre + sizeof rv_ap1 + sizeof rv_ap2 + sizeof dl_l + sizeof dl_r
                              + sizeof s_mv + sizeof s_sv + sizeof s_av + sizeof s_q + sizeof b_l * 4);
    s_stats.mem_total = m4 - m0 + s_stats.mem_fx;
    __sync_synchronize();
    s_init_done = 1;
}


void aud_init(void) {
    aud_init_begin();
    aud_init_work();
}

// ---------------------------------------------------------------- producer api

static int push(const Cmd* c) {
    uint32_t w = s_qw;
    if (w - s_qr >= CMDQ) { s_stats.cmd_dropped++; return 0; }
    s_q[w % CMDQ] = *c;
    __sync_synchronize();
    s_qw = w + 1;
    return 1;
}

static int32_t new_handle(void) {
    int32_t h = s_next_handle++;
    if (s_next_handle >= 0x3fffffff) s_next_handle = 1;
    return h;
}

static float finite_or(float x, float d) { return is_finite_bits(x) && x > -1e9f && x < 1e9f ? x : d; }

int aud_sfx_play(int id, float vol, float pitch, float pan) {
    if (!s_inited || id < 0 || id >= SFX_COUNT) return -1;
    const AudSfx* sx = aud_sfx_get(id);
    if (!sx || !sx->s.data || !sx->s.len) return -1;
    vol = finite_or(vol, 0);
    if (vol <= 0.001f) return -1;
    // the same sound fired many times inside one audio buffer collapses to a few copies
    uint32_t mark = s_render_count;
    if (s_burst_mark[id] != mark) { s_burst_mark[id] = mark; s_burst_n[id] = 0; }
    if (s_burst_n[id] >= 3) return -1;
    s_burst_n[id]++;
    Cmd c = {C_SFX_PLAY, (uint8_t)id, 0, new_handle(), clampf_(vol, 0, 2), clampf_(finite_or(pitch, 1), 0.25f, 4.0f), clampf_(finite_or(pan, 0), -1, 1),
             aud_platform_now_us()};
    return push(&c) ? c.h : -1;
}

void aud_sfx_stop(int handle) {
    if (!s_inited || handle <= 0) return;
    Cmd c = {C_SFX_STOP, 0, 0, handle, 0, 0, 0};
    push(&c);
}

int aud_sfx_loop(int id, float vol, float pitch) {
    if (!s_inited || id < 0 || id >= SFX_COUNT) return -1;
    const AudSfx* sx = aud_sfx_get(id);
    if (!sx || !sx->s.data || !sx->s.len) return -1;
    Cmd c = {C_SFX_LOOP, (uint8_t)id, 0, new_handle(), clampf_(finite_or(vol, 0), 0, 2), clampf_(finite_or(pitch, 1), 0.25f, 4.0f), 0};
    return push(&c) ? c.h : -1;
}

void aud_sfx_loop_set(int handle, float vol, float pitch, float pan) {
    if (!s_inited || handle <= 0) return;
    Cmd c = {C_SFX_SET, 0, 0, handle, clampf_(finite_or(vol, 0), 0, 2), clampf_(finite_or(pitch, 1), 0.25f, 4.0f), clampf_(finite_or(pan, 0), -1, 1)};
    push(&c);
}

void aud_music_play(int id) {
    if (!s_inited) return;
    if (id < 0 || id >= MUS_COUNT) { aud_music_stop(0.5f); return; }
    if (id == s_cur_music && !s_finished) return;
    Cmd c = {C_MUS_PLAY, (uint8_t)id, 0, s_cur_run + 1, 0, 0, 0};
    if (push(&c)) { s_cur_music = id; s_cur_run++; s_finished = 0; }
}

void aud_music_stop(float fade_seconds) {
    if (!s_inited) return;
    Cmd c = {C_MUS_STOP, 0, 0, 0, clampf_(finite_or(fade_seconds, 0), 0, 30), 0, 0};
    if (push(&c)) s_cur_music = MUS_NONE;
}

void aud_music_rush(int on) {
    if (!s_inited) return;
    Cmd c = {C_MUS_RUSH, on != 0, 0, 0, 0, 0, 0};
    push(&c);
}
void aud_music_set_layer(float intensity) {
    if (!s_inited) return;
    Cmd c = {C_MUS_LAYER, 0, 0, 0, clampf_(finite_or(intensity, 0), 0, 1), 0, 0};
    push(&c);
}

void aud_music_pause(int held) {
    if (!s_inited) return;
    Cmd c = {C_MUS_PAUSE, 0, 0, 0, held ? 1.0f : 0.0f, 0, 0};
    push(&c);
}

void aud_music_count_in(float lead) {
    if (!s_inited) return;
    Cmd c = {C_MUS_COUNT, 0, 0, 0, clampf_(finite_or(lead, 0), 0, 4), 0, 0, aud_platform_now_us()};
    if (push(&c)) s_finished = 0;
}

void aud_music_finish(void) {
    if (!s_inited) return;
    Cmd c = {C_MUS_FINISH, 0, 0, 0, 0, 0, 0, aud_platform_now_us()};
    if (push(&c)) s_finished = 1;
}

void aud_music_set_tempo(float scale) {
    if (!s_inited) return;
    Cmd c = {C_MUS_TEMPO, 0, 0, 0, clampf_(finite_or(scale, 1), 0.25f, 4.0f), 0, 0};
    push(&c);
}

int aud_music_current(void) { return s_cur_music; }

uint32_t aud_frames_rendered(void) { return s_frames; }

float aud_music_beats_at(uint32_t frame) {
    if (!s_inited || s_cur_music < 0) return 0;
    uint32_t n = s_anch_n;
    for (uint32_t k = 1; k < NANCH && k <= n; k++) {
        const Anchor* a = &s_anch[(n - k) % NANCH];
        uint32_t s0, f0, f1;
        float b0, b1;
        int32_t run;
        do {
            s0 = a->seq;
            __sync_synchronize();
            f0 = a->f0; f1 = a->f1; b0 = a->b0; b1 = a->b1; run = a->run;
            __sync_synchronize();
        } while ((s0 & 1) || s0 != a->seq);
        if ((int32_t)(frame - f0) < 0) continue;
        // the frame belongs to the old track, an earlier run of this one or silence: the new one hasn't been heard yet
        if (run != s_cur_run) return 0;
        float b = b0 + (b1 - b0) * (float)(int32_t)(frame - f0) / (float)(f1 != f0 ? f1 - f0 : 1);
        return b > 0 ? b : 0;
    }
    return 0;
}

const BeatMap* aud_music_beatmap(int id) {
    const AudSong* sg = aud_song_get(id);
    return sg && sg->map.lead ? &sg->map : NULL;
}

float aud_music_bpm(void) {
    const AudSong* sg = s_inited && s_cur_music >= 0 ? aud_song_get(s_cur_music) : NULL;
    return sg ? sg->bpm : 0;
}

float aud_level(void) { return s_level; }

void aud_set_volume(float music, float sfx) {
    if (!s_inited) return;
    Cmd c = {C_VOLUME, 0, 0, 0, clampf_(finite_or(music, 1), 0, 1), clampf_(finite_or(sfx, 1), 0, 1), 0};
    push(&c);
}

void aud_ambience(int id, int night) {
    if (!s_inited) return;
    if (id < 0 || id >= AMB_COUNT) id = AMB_NONE;
    night = night ? 1 : 0;
    if (id == s_cur_amb && (id == AMB_NONE || night == s_cur_amb_night)) return;
    Cmd c = {C_AMB, (uint8_t)(id == AMB_NONE ? 0xff : id), 0, night, 0, 0, 0};
    if (push(&c)) { s_cur_amb = id; s_cur_amb_night = night; }
}

void aud_ambience_volume(float v) {
    if (!s_inited) return;
    Cmd c = {C_AMB_VOL, 0, 0, 0, clampf_(finite_or(v, 1), 0, 1), 0, 0};
    push(&c);
}

// one step: weight (louder, a touch lower and fuller) follows speed; variants and pitch
// spread come from the sfx table so a run never repeats itself
int aud_sfx_footstep(int surface, float speed, float pan) {
    static const int map[5] = {SFX_FOOT_SAND, SFX_FOOT_WOOD, SFX_FOOT_STONE, SFX_FOOT_GRASS, SFX_FOOT_WATER};
    if (surface < 0 || surface > 4) return -1;
    float sp = clampf_(finite_or(speed, 0.5f), 0, 1);
    return aud_sfx_play(map[surface], 0.32f + 0.68f * sp, 1.04f - 0.09f * sp, pan);
}

void aud_frame(void) {}

const AudStats* aud_stats(void) { return &s_stats; }
void aud_stats_reset_peaks(void) { s_stats.peak_music_voices = s_stats.peak_sfx_voices = 0; s_stats.limiter_min_gain = 1.0f; }

int aud_song_info(int id, double* intro_sec, double* loop_sec) {
    const AudSong* sg = aud_song_get(id);
    if (!sg) return 0;
    double tpsec = (double)sg->bpm * AUD_PPQ / 60.0;
    if (intro_sec) *intro_sec = sg->loop_t0 / tpsec;
    if (loop_sec) *loop_sec = (sg->loop_t1 - sg->loop_t0) / tpsec;
    return 1;
}

void aud_debug_solo_part(int part) { s_solo = part; }

// tools only: count live voices, and describe the first live sfx voice (id, loop, stage)
int aud_debug_live_voices(int* sfx_id, int* loop, int* stage) {
    int n = 0;
    for (int i = 0; i < AUD_MAX_MVOICES; i++) n += s_mv[i].stage != ST_FREE;
    for (int i = 0; i < AUD_MAX_AVOICES; i++) n += s_av[i].stage != ST_FREE;
    for (int i = 0; i < AUD_MAX_SVOICES; i++) {
        if (s_sv[i].stage == ST_FREE) continue;
        if (!n && sfx_id) { *sfx_id = s_sv[i].sfx; *loop = s_sv[i].loop; *stage = s_sv[i].stage; }
        n++;
    }
    return n;
}

// tools only: silence everything and clear fx/limiter state between renders
void aud_debug_reset(void) {
    memset(s_mv, 0, sizeof s_mv);
    memset(s_sv, 0, sizeof s_sv);
    memset(s_pl, 0, sizeof s_pl);
    memset(rv_line, 0, sizeof rv_line); memset(rv_pre, 0, sizeof rv_pre);
    memset(rv_ap1, 0, sizeof rv_ap1); memset(rv_ap2, 0, sizeof rv_ap2);
    memset(rv_lp, 0, sizeof rv_lp); rv_hp_z = 0;
    memset(dl_l, 0, sizeof dl_l); memset(dl_r, 0, sizeof dl_r);
    dl_lp_l = dl_lp_r = dl_hp = 0;
    memset(lim_buf_l, 0, sizeof lim_buf_l); memset(lim_buf_r, 0, sizeof lim_buf_r);
    memset(up_l, 0, sizeof up_l); memset(up_r, 0, sizeof up_r);
    dc_xl = dc_yl = dc_xr = dc_yr = 0;
    lim_peak_prev = 0; lim_g = 1.0f;
    s_tempo = s_tempo_target = 1.0f;
    s_layer = s_layer_t = s_layer_ask = 0;
    s_duck = 1.0f;
    s_cur_music = MUS_NONE;
    s_finished = 0;
    s_pend_mus = s_land_at = -1;
    memset(s_heard, 0, sizeof s_heard);
    dl_time = dl_time_t = 10800.0f;
    reverb_defaults();
    s_mvol = s_svol = s_mvol_t = s_svol_t = 1.0f;
    memset(s_burst_mark, 0, sizeof s_burst_mark);
    memset(s_burst_n, 0, sizeof s_burst_n);
    memset(s_anch, 0, sizeof s_anch);
    s_anch_n = 0;
    s_frames = 0;
    memset(s_lvl_ring, 0, sizeof s_lvl_ring);
    s_lvl_sum = 0; s_lvl_pos = 0; s_level = 0;
    // same random/round-robin state as a freshly booted console, so renders match the dol
    s_rng = 0x2545f491u;
    aud_sfx_reset_round_robin();
    memset(s_av, 0, sizeof s_av);
    aud_amb_reset();
    s_avol = s_avol_t = 1.0f; s_amb_duck = 1.0f;
    s_cur_amb = AMB_NONE; s_cur_amb_night = 0;
    s_qr = s_qw;
}

void aud_debug_play_note(int patch, int note, int vel, float dur_sec) {
    const AudPatch* pt = &g_aud_patch[patch];
    static AudSong dummy;
    static AudEvent ev;
    dummy.nparts = 1;
    dummy.part[0].patch = (uint8_t)patch; dummy.part[0].vol = 1; dummy.part[0].pan = 0;
    ev.note = (uint8_t)note; ev.vel = (uint8_t)vel; ev.part = 0;
    ev.dur = 1;
    music_note(OWN_DBG, &dummy, &ev, 0, 0);
    // debug voices count their note-off down in frames (see render_block)
    for (int i = 0; i < AUD_MAX_MVOICES; i++) {
        Voice* v = &s_mv[i];
        if (v->owner == OWN_DBG && v->stage != ST_FREE && v->off_tick >= 0 && v->serial == s_serial) v->off_tick = dur_sec * AUD_RATE;
        if (v->owner == OWN_DBG && v->stage != ST_FREE && v->off_tick >= 0 && v->serial == s_serial - 1 && pt->unison > 1) v->off_tick = dur_sec * AUD_RATE;
    }
}
