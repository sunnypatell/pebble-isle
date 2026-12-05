// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// native renderer for the platform-neutral synth core. writes every track (intro +
// two full loops), every sfx, per-part stems, patch notes and a replica of the wii
// test dol's timeline to build/audio/, plus a json manifest for analyze.py.
//
//   tools/audio/build_native.sh && build/audio/render.exe [all|music|sfx|replica|stems|patches|bench]
#include "test_script.h"
#include "../../src/core/audio_score.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#define MKDIR(p) mkdir(p, 0755)
#endif

static const char* OUT = "build/audio";

void* aud_platform_alloc(uint32_t bytes) {
    uint8_t* p = (uint8_t*)malloc(bytes + 32);
    return p ? (void*)(((uintptr_t)p + 31) & ~(uintptr_t)31) : NULL;   // leaks the offset: tool only
}
void aud_platform_free(void* p) { (void)p; }
uint32_t aud_platform_now_us(void) { return 0; }

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

static void log_cb(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

static double s_prof_last, s_prof_sfx;
static void prof_cb(const char* stage) {
    double t = now_s(), dt = t - s_prof_last;
    s_prof_last = t;
    // sfx report as one stage
    if (!strncmp(stage, "sfx", 3)) {
        s_prof_sfx += dt;
        int id = atoi(stage + 3);
        if (dt > 0.0015) printf("  init sfx %-10s %6.2f ms\n", id < SFX_COUNT ? k_sfx_names[id] : "(ambience)", dt * 1e3);
        if (id == AUD_SFX_TOTAL - 1) { printf("  init %-12s %6.2f ms\n", "sfx(all)", s_prof_sfx * 1e3); s_prof_sfx = 0; }
        return;
    }
    printf("  init %-12s %6.2f ms\n", stage, dt * 1e3);
}

static void write_wav(const char* path, const int16_t* d, uint32_t frames) {
    FILE* f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); return; }
    uint32_t bytes = frames * 4, v;
    uint16_t s;
    fwrite("RIFF", 1, 4, f); v = 36 + bytes; fwrite(&v, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f); v = 16; fwrite(&v, 4, 1, f);
    s = 1; fwrite(&s, 2, 1, f); s = 2; fwrite(&s, 2, 1, f);
    v = AUD_RATE; fwrite(&v, 4, 1, f); v = AUD_RATE * 4; fwrite(&v, 4, 1, f);
    s = 4; fwrite(&s, 2, 1, f); s = 16; fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f);
    fwrite(d, 4, frames, f);
    fclose(f);
}

typedef struct { int16_t* d; uint32_t n, cap; } Buf;
static void buf_reserve(Buf* b, uint32_t frames) {
    if (frames <= b->cap) return;
    b->d = (int16_t*)realloc(b->d, (size_t)frames * 4);
    b->cap = frames;
}

// renders `frames` (rounded up to whole buffers) and appends; returns cpu seconds spent
static double render_into(Buf* b, uint32_t frames) {
    uint32_t nb = (frames + TS_BUF - 1) / TS_BUF;
    buf_reserve(b, b->n + nb * TS_BUF);
    double t0 = now_s();
    for (uint32_t i = 0; i < nb; i++) { aud_render(b->d + 2 * (size_t)b->n, TS_BUF); b->n += TS_BUF; }
    return now_s() - t0;
}

static FILE* s_manifest;
static int s_first_entry = 1;
static void manifest(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fprintf(s_manifest, "%s", s_first_entry ? "  " : ",\n  ");
    s_first_entry = 0;
    vfprintf(s_manifest, fmt, ap);
    va_end(ap);
}

static void do_music(void) {
    Buf b = {0};
    double tot_cpu = 0, tot_audio = 0;
    for (int id = 0; id < MUS_COUNT; id++) {
        double intro, loop;
        aud_song_info(id, &intro, &loop);
        uint32_t fi = (uint32_t)(intro * AUD_RATE + 0.5), fl = (uint32_t)(loop * AUD_RATE + 0.5);
        uint32_t want = fi + 2 * fl;
        aud_debug_reset();
        aud_stats_reset_peaks();
        aud_music_play(id);
        b.n = 0;
        double cpu = render_into(&b, want + AUD_RATE);   // one extra second to inspect what follows loop 2
        const AudStats* st = aud_stats();
        char path[256];
        snprintf(path, sizeof path, "%s/music_%s.wav", OUT, k_mus_names[id]);
        write_wav(path, b.d, b.n);
        double secs = (double)b.n / AUD_RATE;
        tot_cpu += cpu; tot_audio += secs;
        printf("music %-8s intro %5.2fs loop %6.2fs  render %.3fs cpu = %6.1fx realtime  peak voices %2d  lim min %.3f\n",
               k_mus_names[id], intro, loop, cpu, secs / cpu, st->peak_music_voices, st->limiter_min_gain);
        manifest("{\"kind\":\"music\",\"name\":\"%s\",\"file\":\"music_%s.wav\",\"intro\":%u,\"loop\":%u,\"bpm\":%.2f,"
                 "\"peak_voices\":%d,\"lim_min\":%.4f,\"x_realtime\":%.1f}",
                 k_mus_names[id], k_mus_names[id], fi, fl, aud_song_get(id)->bpm, st->peak_music_voices,
                 st->limiter_min_gain, secs / cpu);
    }
    printf("music total: %.1f s audio in %.2f s cpu (%.0fx realtime, %.0f frames/s)\n",
           tot_audio, tot_cpu, tot_audio / tot_cpu, tot_audio * AUD_RATE / tot_cpu);
    free(b.d);
}

static const char* sfx_name(int id) {
    static const char* const amb[] = {"amb_murmur", "amb_cricket", "amb_laugh", "amb_creak", "amb_clink", "amb_knock", "amb_halyard", "amb_crackle"};
    return id < SFX_COUNT ? k_sfx_names[id] : amb[id - SFX_COUNT];
}

static void do_sfx(void) {
    Buf b = {0};
    for (int id = 0; id < AUD_SFX_TOTAL; id++) {
        const AudSfx* fx = aud_sfx_get(id);
        double len = (double)fx->s.len / fx->s.rate;
        aud_debug_reset();
        b.n = 0;
        if (aud_sfx_get(id)->s.loop) {
            int h = -1;
            if (id < SFX_COUNT) h = aud_sfx_loop(id, 1.0f, 1.0f);
            else aud_amb_spawn(id, 1.0f, 1.0f, 0.0f, -1, 1);
            render_into(&b, (uint32_t)(len * 2.5 * AUD_RATE));
            if (h > 0) aud_sfx_stop(h); else aud_amb_kill_slot(-1);
            render_into(&b, AUD_RATE / 2);
        } else if (id >= SFX_COUNT) {
            // private ambience samples go through the director's pool at unity gain
            aud_amb_spawn(id, 1.0f, 1.0f, 0.0f, -1, 0);
            render_into(&b, (uint32_t)((len + 0.9) * AUD_RATE));
        } else {
            aud_sfx_play(id, 1.0f, 1.0f, 0.0f);
            render_into(&b, (uint32_t)((len + 0.9) * AUD_RATE));
        }
        char path[256];
        snprintf(path, sizeof path, "%s/sfx_%s.wav", OUT, sfx_name(id));
        write_wav(path, b.d, b.n);
        manifest("{\"kind\":\"sfx\",\"name\":\"%s\",\"file\":\"sfx_%s.wav\",\"len\":%.4f,\"rate\":%.0f,\"vars\":%d,"
                 "\"gain\":%.3f,\"loop_frames\":%u}",
                 sfx_name(id), sfx_name(id), len, fx->s.rate, fx->nvar, fx->gain,
                 fx->s.loop && id < SFX_COUNT ? (uint32_t)(len * AUD_RATE + 0.5) : 0);
        // the raw pre-rendered variants too (no engine processing), for click/seam checks
        for (int v = 0; v < fx->nvar; v++) {
            const AudSample* s = &fx->var[v];
            int16_t* st = (int16_t*)malloc((size_t)s->len * 4);
            for (uint32_t i = 0; i < s->len; i++) st[2 * i] = st[2 * i + 1] = s->data[i];
            snprintf(path, sizeof path, "%s/raw/sfx_%s_v%d_%dhz.wav", OUT, sfx_name(id), v, (int)s->rate);
            write_wav(path, st, s->len);   // header says 48k; analyze.py reads the true rate from the name
            free(st);
        }
    }
    free(b.d);
}

static void do_replica(void) {
    Buf b = {0};
    aud_debug_reset();
    script_init();
    double ph_cpu[PH_COUNT] = {0}, ph_max[PH_COUNT] = {0};
    uint32_t ph_n[PH_COUNT] = {0};
    for (uint32_t n = 0;; n++) {
        if (!script_step(n)) break;
        buf_reserve(&b, b.n + TS_BUF);
        double t0 = now_s();
        aud_render(b.d + 2 * (size_t)b.n, TS_BUF);
        double dt = now_s() - t0;
        b.n += TS_BUF;
        ph_cpu[ts_phase] += dt;
        ph_n[ts_phase]++;
        if (dt > ph_max[ts_phase]) ph_max[ts_phase] = dt;
    }
    char path[256];
    snprintf(path, sizeof path, "%s/replica.wav", OUT);
    write_wav(path, b.d, b.n);
    printf("replica: %.1f s, %u buffers\n", (double)b.n / AUD_RATE, b.n / TS_BUF);
    const double buf_us = 1e6 * TS_BUF / AUD_RATE;
    for (int p = 1; p < PH_END; p++) {
        if (!ph_n[p]) continue;
        printf("  host %-8s avg %7.1f us/buf (%5.2f%% of a buffer)  max %7.1f us\n", phase_name(p),
               1e6 * ph_cpu[p] / ph_n[p], 100.0 * 1e6 * ph_cpu[p] / ph_n[p] / buf_us, 1e6 * ph_max[p]);
    }
    manifest("{\"kind\":\"replica\",\"file\":\"replica.wav\",\"frames\":%u}", b.n);
    for (int i = 0; i < SFX_COUNT; i++)
        if (i != SFX_WIND) manifest("{\"kind\":\"replica_sfx\",\"name\":\"%s\",\"frame\":%u}", k_sfx_names[i], ts_sfx_at[i] * TS_BUF);
    manifest("{\"kind\":\"replica_marks\",\"loop\":%u,\"amb\":%u,\"busy\":%u,\"end\":%u}", ts_loop_at * TS_BUF, ts_amb_at * TS_BUF, ts_busy_at * TS_BUF, ts_end_at * TS_BUF);
    free(b.d);
}

static void do_stems(void) {
    Buf b = {0};
    char dir[256];
    snprintf(dir, sizeof dir, "%s/stems", OUT);
    MKDIR(dir);
    for (int id = 0; id < MUS_COUNT; id++) {
        const AudSong* sg = aud_song_get(id);
        double intro, loop;
        aud_song_info(id, &intro, &loop);
        uint32_t want = (uint32_t)((intro + loop) * AUD_RATE);
        for (int p = 0; p < sg->nparts; p++) {
            aud_debug_reset();
            aud_debug_solo_part(p);
            aud_music_play(id);
            b.n = 0;
            render_into(&b, want);
            char path[600];
            snprintf(path, sizeof path, "%s/%s_p%d.wav", dir, k_mus_names[id], p);
            write_wav(path, b.d, want);
            manifest("{\"kind\":\"stem\",\"song\":\"%s\",\"part\":%d,\"patch\":%d,\"file\":\"stems/%s_p%d.wav\"}",
                     k_mus_names[id], p, sg->part[p].patch, k_mus_names[id], p);
        }
        aud_debug_solo_part(-1);
    }
    free(b.d);
}

static void do_patches(void) {
    static const char* names[P_COUNT] = {"epiano", "vibes", "marimba", "steelpan", "bell", "nylon", "guitar", "eguitar",
                                         "fingerbass", "slapbass", "synthbass", "tuba", "brass", "flute", "lead", "pad",
                                         "strings", "organ", "timpani", "drums"};
    static const int notes[P_COUNT] = {64, 72, 72, 72, 84, 59, 60, 64, 40, 40, 40, 41, 67, 79, 72, 64, 67, 60, 45, 0};
    Buf b = {0};
    for (int p = 0; p < P_COUNT; p++) {
        if (p == P_DRUMS) continue;
        // a short scale run then one long note, to hear zones and sustain
        aud_debug_reset();
        b.n = 0;
        int n0 = notes[p];
        for (int k = 0; k < 8; k++) {
            static const int sc[8] = {0, 2, 4, 5, 7, 9, 11, 12};
            aud_debug_play_note(p, n0 - 12 + sc[k], 100, 0.2f);
            render_into(&b, AUD_RATE / 4);
        }
        aud_debug_play_note(p, n0, 100, 1.2f);
        render_into(&b, AUD_RATE * 2);
        char path[256];
        snprintf(path, sizeof path, "%s/patch_%s.wav", OUT, names[p]);
        write_wav(path, b.d, b.n);
        manifest("{\"kind\":\"patch\",\"name\":\"%s\",\"file\":\"patch_%s.wav\"}", names[p], names[p]);
    }
    free(b.d);
}

// every location by day and night (45 s), footstep runs per surface, and the ambience cost
static void do_amb(void) {
    Buf b = {0};
    double cpu = 0, secs = 0;
    for (int night = 0; night < 2; night++) {
        for (int id = 0; id < AMB_COUNT; id++) {
            aud_debug_reset();
            aud_ambience(id, night);
            b.n = 0;
            cpu += render_into(&b, AUD_RATE * 45);
            secs += 45;
            char path[256];
            snprintf(path, sizeof path, "%s/amb_%s_%s.wav", OUT, k_amb_names[id], night ? "night" : "day");
            write_wav(path, b.d, b.n);
            manifest("{\"kind\":\"amb\",\"name\":\"%s_%s\",\"file\":\"amb_%s_%s.wav\"}",
                     k_amb_names[id], night ? "night" : "day", k_amb_names[id], night ? "night" : "day");
        }
    }
    printf("ambience: %.0f s rendered in %.2f s (%.1f us/buf, %.3f%% of a buffer on host)\n", secs, cpu,
           1e6 * cpu / (secs * AUD_RATE / TS_BUF), 100.0 * cpu / secs);
    static const char* const surf[5] = {"sand", "wood", "stone", "grass", "water"};
    for (int sf = 0; sf < 5; sf++) {
        aud_debug_reset();
        b.n = 0;
        for (int k = 0; k < 10; k++) {
            aud_sfx_footstep(sf, k < 5 ? 0.3f : 0.95f, (k & 1) ? 0.2f : -0.2f);
            render_into(&b, (uint32_t)(0.33f * AUD_RATE));
        }
        render_into(&b, AUD_RATE / 2);
        char path[256];
        snprintf(path, sizeof path, "%s/steps_%s.wav", OUT, surf[sf]);
        write_wav(path, b.d, b.n);
        manifest("{\"kind\":\"steps\",\"name\":\"%s\",\"file\":\"steps_%s.wav\"}", surf[sf], surf[sf]);
    }
    aud_debug_reset();
    b.n = 0;
    int h = aud_sfx_loop(SFX_MOTOR_LOOP, 0.8f, 0.8f);
    for (int k = 0; k <= 150; k++) {
        float u = (float)k / 150.0f, thr = u < 0.5f ? u * 2.0f : 2.0f - u * 2.0f;
        aud_sfx_loop_set(h, 0.6f + 0.4f * thr, 0.8f + 1.2f * thr, 0.0f);
        render_into(&b, 1024);
    }
    aud_sfx_stop(h);
    render_into(&b, AUD_RATE / 2);
    char tp[256];
    snprintf(tp, sizeof tp, "%s/steps_motor_throttle.wav", OUT);
    write_wav(tp, b.d, b.n);
    manifest("{\"kind\":\"steps\",\"name\":\"motor throttle sweep\",\"file\":\"steps_motor_throttle.wav\"}");
    free(b.d);
}

// robustness gate: the shared api-abuse script against the engine, ~33 s of audio
static int do_stress(void) {
    Buf b = {0};
    aud_debug_reset();
    aud_stats_reset_peaks();
    const AudStats* st = aud_stats();
    uint32_t nan0 = st->nan_blocks, drop0 = st->cmd_dropped;
    int16_t blk[TS_BUF * 2];
    render_into(&b, TS_BUF);
    int vm0 = st->music_voices, vs0 = st->sfx_voices;
    StressStats ss;
    memset(&ss, 0, sizeof ss);
    uint32_t fullscale = 0;
    double t0 = now_s(), worst = 0;
    for (uint32_t f = 0; f < 3000; f++) {
        stress_step(f, &ss);
        if (f & 1) {
            double a = now_s();
            aud_render(blk, TS_BUF);
            double d = now_s() - a;
            if (d > worst) worst = d;
            buf_reserve(&b, b.n + TS_BUF);
            memcpy(b.d + 2 * (size_t)b.n, blk, sizeof blk);
            b.n += TS_BUF;
            for (int i = 0; i < TS_BUF * 2; i++) if (blk[i] >= 32760 || blk[i] <= -32760) fullscale++;
        }
    }
    double secs = now_s() - t0;
    int pm = st->peak_music_voices, ps = st->peak_sfx_voices;
    stress_finish(&ss);
    // 10 s: the longest one-shot (2.2 s) can run 4x longer at the clamped minimum pitch
    for (int i = 0; i < 470; i++) aud_render(blk, TS_BUF);
    int lid = -1, lloop = 0, lstage = 0;
    int live = aud_debug_live_voices(&lid, &lloop, &lstage);
    if (live) printf("stress: %d voices still live, first: sfx %d loop %d stage %d\n", live, lid, lloop, lstage);
    printf("stress: %u frames, %u sfx_play (%u refused), %u loops started, %u loop_set, %u stops, %u music calls\n",
           3000u, ss.plays, ss.refused, ss.loops_started, ss.loop_sets, ss.stops, ss.music_calls);
    printf("stress: voices before m%d s%d, peak m%d s%d, after m%d s%d | nan blocks %u | dropped cmds %u | full-scale samples %u | worst render %.1f us | %.2f s cpu\n",
           vm0, vs0, pm, ps, st->music_voices, st->sfx_voices, st->nan_blocks - nan0, st->cmd_dropped - drop0, fullscale,
           worst * 1e6, secs);
    char path[256];
    snprintf(path, sizeof path, "%s/stress.wav", OUT);
    write_wav(path, b.d, b.n);
    int ok = st->music_voices == 0 && st->sfx_voices == 0 && st->nan_blocks == nan0 && fullscale == 0;
    printf("stress: %s\n", ok ? "PASS" : "FAIL");
    free(b.d);
    return ok;
}

// worst case cost: two songs crossfading plus a full sfx pool
static void do_bench(void) {
    Buf b = {0};
    aud_debug_reset();
    aud_music_play(MUS_TITLE);
    render_into(&b, AUD_RATE * 20);
    b.n = 0;
    aud_music_play(MUS_PAINT);
    for (int i = 0; i < AUD_MAX_SVOICES; i++) aud_sfx_play(i % (SFX_COUNT - 1), 0.5f, 0.9f + 0.01f * i, 0);
    double cpu = render_into(&b, TS_BUF * 30);
    const AudStats* st = aud_stats();
    printf("bench crossfade+full sfx: %.1f us/buf on host (%.2f%% of a buffer), voices m%d s%d\n",
           1e6 * cpu / 30, 100.0 * cpu / 30 / (TS_BUF / (double)AUD_RATE), st->music_voices, st->sfx_voices);
    free(b.d);
}

int main(int argc, char** argv) {
    const char* mode = argc > 1 ? argv[1] : "all";
    int all = !strcmp(mode, "all");
    g_aud_log = log_cb;
    MKDIR("build");
    MKDIR(OUT);
    char raw[256];
    snprintf(raw, sizeof raw, "%s/raw", OUT);
    MKDIR(raw);
    if (!strcmp(mode, "prof")) g_aud_prof = prof_cb;
    double t0 = now_s();
    s_prof_last = t0;
    aud_init();
    double t_init = now_s() - t0;
    const AudStats* st = aud_stats();
    printf("init %.1f ms on host | memory total %.1f KB (instruments+drums %.1f KB, sfx %.1f KB, songs %.1f KB, fx+voices %.1f KB)\n",
           t_init * 1e3, st->mem_total / 1024.0, st->mem_samples / 1024.0, st->mem_sfx / 1024.0,
           st->mem_songs / 1024.0, st->mem_fx / 1024.0);
    for (int id = 0; id < MUS_COUNT; id++) {
        const AudSong* sg = aud_song_get(id);
        printf("  song %-8s %5u events\n", k_mus_names[id], sg->nev);
    }
    if (!strcmp(mode, "mem")) {
        for (int p = 0; p < P_COUNT; p++) {
            uint32_t b = 0;
            for (int z = 0; z < g_aud_patch[p].nzones; z++) b += (g_aud_patch[p].zone[z]->len + 2) * 2;
            printf("  patch %2d %7.1f KB\n", p, b / 1024.0);
        }
        for (int d = 0; d < DR_COUNT; d++)
            printf("  drum %2d %7.1f KB\n", d, g_aud_drum[d].s ? (g_aud_drum[d].s->len + 2) * 2 / 1024.0 : 0.0);
        for (int i = 0; i < SFX_COUNT; i++) {
            const AudSfx* fx = aud_sfx_get(i);
            uint32_t b = 0;
            for (int v = 0; v < fx->nvar; v++) b += (fx->var[v].len + 2) * 2;
            printf("  sfx %-10s %7.1f KB\n", k_sfx_names[i], b / 1024.0);
        }
        return 0;
    }
    char mpath[256];
    snprintf(mpath, sizeof mpath, "%s/manifest_%s.json", OUT, mode);
    s_manifest = fopen(mpath, "w");
    fprintf(s_manifest, "{\"init_ms\":%.2f,\"mem_total\":%u,\"mem_samples\":%u,\"mem_sfx\":%u,\"mem_songs\":%u,\"mem_fx\":%u,\"items\":[\n",
            t_init * 1e3, st->mem_total, st->mem_samples, st->mem_sfx, st->mem_songs, st->mem_fx);
    if (all || !strcmp(mode, "music")) do_music();
    if (all || !strcmp(mode, "sfx")) do_sfx();
    if (all || !strcmp(mode, "replica")) do_replica();
    if (all || !strcmp(mode, "amb")) do_amb();
    if (!strcmp(mode, "stems")) do_stems();
    if (all || !strcmp(mode, "patches")) do_patches();
    if (all || !strcmp(mode, "bench")) do_bench();
    int stress_ok = 1;
    if (all || !strcmp(mode, "stress")) stress_ok = do_stress();
    fprintf(s_manifest, "\n]}\n");
    fclose(s_manifest);
    return stress_ok ? 0 : 1;
}
