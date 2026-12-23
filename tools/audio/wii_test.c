// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// audio test dol. phase 1 replays tools/audio/test_script.h on the audio thread (same
// commands at the same sample positions as the native replica, so the dolphin dump can
// be compared against build/audio/replica.wav). phase 2 hammers the real main-thread api
// (sfx_play spam, loop updates, crossfades) while measuring call cost. results go to
// sd:/pebble/test/log.txt, then the console powers off.
#include <gccore.h>
#include <fat.h>
#include <ogc/lwp_watchdog.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <sys/stat.h>

#include "../../src/core/audio.h"
#include "../../src/core/audio_backend.h"
#include "../../src/core/mem.h"
#include "../../src/core/test.h"
// the robustness phase drives the real public api, not the engine directly
#define ST_SFX_PLAY(id, v, p, pn) sfx_play((id), (v), (p), (pn))
#define ST_SFX_STOP(h) sfx_stop(h)
#define ST_SFX_LOOP(id, v, p) sfx_loop((id), (v), (p))
#define ST_SFX_LOOP_SET(h, v, p, pn) sfx_loop_set((h), (v), (p), (pn))
#define ST_MUSIC_PLAY(id) music_play(id)
#define ST_MUSIC_STOP(f) music_stop(f)
#define ST_TEMPO(s) music_set_tempo(s)
#define ST_LAYER(v) music_set_layer(v)
#define ST_RUSH(on) music_rush(on)
#define ST_COUNT_IN(s) music_count_in(s)
#define ST_FINISH() music_finish()
#define ST_VOLUME(m, s) audio_set_volume((m), (s))
#define ST_AMB(id, night) audio_ambience((id), (night))
#define ST_AMB_VOL(v) audio_ambience_volume(v)
#define ST_FOOT(s, sp, pn) sfx_footstep((s), (sp), (pn))
#include "test_script.h"

static FILE* s_log;
static void logf_(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void logf_(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    if (s_log) { va_start(ap, fmt); vfprintf(s_log, fmt, ap); va_end(ap); fflush(s_log); }
}

// mem.c reports allocation failure through the game's test harness; this dol has its own log
bool test_active(void) { return true; }
int test_get_int(const char* key, int def) { return def; }
bool storage_flush(void) { return true; }
void test_log(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    if (s_log) { va_start(ap, fmt); vfprintf(s_log, fmt, ap); va_end(ap); fputc('\n', s_log); fflush(s_log); }
}
void test_finish_now(bool pass, const char* reason) {
    logf_("RESULT %s (%s)\n", pass ? "PASS" : "FAIL", reason);
    if (s_log) fclose(s_log);
    SYS_ResetSystem(SYS_POWEROFF, 0, 0);
}

// heap drift inside the measured phases only: the log itself may grow newlib's printf caches
static long s_phase_leak;
static size_t s_mark;
static void heap_mark(void) { s_mark = pi_heap_used(); }
static void heap_check(void) { s_phase_leak += (long)pi_heap_used() - (long)s_mark; }

static volatile int s_script_done;
static volatile int s_cur_phase;
static u64 s_ph_ticks[PH_COUNT], s_ph_max[PH_COUNT];
static u32 s_ph_n[PH_COUNT];

static uint32_t s_n0;
static void hook(uint32_t n, uint64_t last) {
    // attribute the previous buffer's cost to the phase it was rendered in
    if (s_n0 && n > s_n0) {
        s_ph_ticks[s_cur_phase] += last;
        s_ph_n[s_cur_phase]++;
        if (last > s_ph_max[s_cur_phase]) s_ph_max[s_cur_phase] = last;
    }
    if (s_script_done) return;
    // the script starts on the first buffer after the hook goes in, from a freshly booted engine
    // state (the init test before it played sounds), so it matches the native replica
    if (!s_n0) { s_n0 = n; aud_debug_reset(); script_init(); }
    if (!script_step(n - s_n0)) { s_script_done = 1; s_cur_phase = PH_END; return; }
    s_cur_phase = ts_phase;
}

static const char* sfx_label(int id) { return id >= 0 && id < SFX_COUNT ? k_sfx_names[id] : "(ambience)"; }

// init profile: engine stages report through g_aud_prof
#define PF_MAX 160
static char s_pf_name[PF_MAX][8];
static u64 s_pf_t[PF_MAX];
static int s_pf_n;
static void prof(const char* stage) {
    if (s_pf_n >= PF_MAX) return;
    strncpy(s_pf_name[s_pf_n], stage, 7);
    s_pf_t[s_pf_n++] = gettime();
}

static void video_init(void) {
    VIDEO_Init();
    GXRModeObj* rm = VIDEO_GetPreferredMode(NULL);
    void* fb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rm));
    console_init(fb, 20, 20, rm->fbWidth, rm->xfbHeight, rm->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(rm);
    VIDEO_SetNextFramebuffer(fb);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (rm->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();
}

int main(void) {
    video_init();
    if (fatInitDefault()) {
        mkdir("sd:/pebble", 0777);
        mkdir("sd:/pebble/test", 0777);
        s_log = fopen("sd:/pebble/test/log.txt", "w");
    }
    logf_("audio test dol\n");
    g_aud_prof = prof;
    // newlib caches the bigints behind %f on first use; fill that cache before measuring the heap
    {
        char tmp[96];
        for (double v = 1e-8; v < 1e8; v *= 3.7)
            for (int prec = 0; prec <= 6; prec++) snprintf(tmp, sizeof tmp, "%.*f %+ld", prec, v, (long)v);
    }
    size_t heap0 = pi_heap_used();
    u64 t0 = gettime();
    // incremental init the way a boot splash drives it: one step per frame, sounds requested
    // while later ones are still rendering (the title music has to wait for its instruments)
    u64 step_first = 0, step_max = 0, at_splash = 0, at_music = 0;
    int steps = 0, splash_step = -1, music_step = -1, sting_step = -1;
    for (;;) {
        u64 a = gettime();
        int done = audio_init_step();
        u64 d = gettime() - a;
        steps++;
        if (steps == 1) {
            step_first = d;
            music_play(MUS_TITLE);
            audio_ambience(AMB_PLAZA, false);
        } else if (d > step_max) step_max = d;
        if (sting_step < 0 && aud_sfx_ready(SFX_STING)) sting_step = steps;
        if (splash_step < 0 && aud_sfx_ready(SFX_SPARKLE) && aud_sfx_ready(SFX_UI_CONFIRM)) { splash_step = steps; at_splash = gettime() - t0; }
        if (music_step < 0 && aud_stats()->music_voices > 0) { music_step = steps; at_music = gettime() - t0; }
        if (steps % 5 == 0) { sfx_play(SFX_SPARKLE, 0.6f, 1, 0); sfx_play((SfxId)(steps % SFX_COUNT), 0.4f, 1, 0); }
        if (done) break;
        VIDEO_WaitVSync();
    }
    size_t heap_init = pi_heap_used();
    u64 t_init = gettime() - t0;
    g_aud_prof = NULL;
    for (int f = 0; f < 60; f++) VIDEO_WaitVSync();
    float lvl_after = audio_level();
    int music_after = aud_stats()->music_voices;
    logf_("init steps: %d calls, first %.1f ms (starts asnd), then max %.1f ms per call; logo sting after %d calls, splash sounds after %d calls "
          "(%.0f ms), title music playing after %d calls (%.0f ms); 1 s later level %.3f, %d music voices\n",
          steps, ticks_to_microsecs(step_first) / 1000.0, ticks_to_microsecs(step_max) / 1000.0, sting_step, splash_step,
          ticks_to_microsecs(at_splash) / 1000.0, music_step, ticks_to_microsecs(at_music) / 1000.0, lvl_after, music_after);
    int init_ok = ticks_to_microsecs(step_max) < 12000 && sting_step > 0 && sting_step <= 5 && splash_step > 0 && splash_step <= 10 && music_step > 0
                  && lvl_after > 0.005f && music_after > 0;
    music_stop(0);
    audio_ambience(AMB_NONE, false);
    for (int f = 0; f < 180; f++) VIDEO_WaitVSync();
    audio_backend_set_hook(hook);
    AudioBackendStats bs;
    audio_backend_stats(&bs);
    const AudStats* st = aud_stats();
    logf_("init %.1f ms (engine pre-render + asnd + thread), thread prio %d\n", ticks_to_microsecs(t_init) / 1000.0, bs.thread_prio);
    {
        // group: instruments, drums, sfx (all ids), songs
        u64 prev = t0, sfx = 0;
        for (int i = 0; i < s_pf_n; i++) {
            u64 dt = s_pf_t[i] - prev;
            prev = s_pf_t[i];
            if (!strncmp(s_pf_name[i], "sfx", 3)) {
                sfx += dt;
                if (ticks_to_microsecs(dt) > 8000) logf_("    sfx %-10s %6.1f ms\n", sfx_label(atoi(s_pf_name[i] + 3)), ticks_to_microsecs(dt) / 1000.0);
                continue;
            }
            logf_("  init %-8s %7.1f ms\n", s_pf_name[i], ticks_to_microsecs(dt) / 1000.0);
        }
        logf_("  init sfx(all) %7.1f ms\n", ticks_to_microsecs(sfx) / 1000.0);
    }
    logf_("memory %.1f KB total: instruments+drums %.1f KB, sfx %.1f KB, songs %.1f KB, fx+voices %.1f KB\n",
          st->mem_total / 1024.0, st->mem_samples / 1024.0, st->mem_sfx / 1024.0, st->mem_songs / 1024.0, st->mem_fx / 1024.0);
    logf_("heap: %.1f KB before audio_init, %.1f KB after (+%.1f KB), peak %.1f KB\n", heap0 / 1024.0, heap_init / 1024.0,
          (heap_init - heap0) / 1024.0, pi_heap_peak() / 1024.0);

    // phase 1: deterministic script on the audio thread
    u32 frames = 0;
    heap_mark();
    while (!s_script_done && frames < 60 * 360) { VIDEO_WaitVSync(); frames++; }
    heap_check();
    audio_backend_stats(&bs);
    logf_("script %s after %u vsyncs, %u buffers, %u callbacks, %u underruns\n", s_script_done ? "done" : "TIMEOUT",
          frames, bs.buffers_rendered, bs.callbacks, bs.underruns);
    const double buf_us = 1e6 * TS_BUF / AUD_RATE;
    double worst = 0;
    for (int p = 1; p < PH_END; p++) {
        if (!s_ph_n[p]) continue;
        double avg = ticks_to_microsecs(s_ph_ticks[p]) / (double)s_ph_n[p];
        double mx = ticks_to_microsecs(s_ph_max[p]);
        if (avg > worst) worst = avg;
        logf_("  cpu %-8s avg %7.1f us/buf = %5.2f%%  max %7.1f us = %5.2f%%  (%u bufs)\n", phase_name(p), avg,
              100.0 * avg / buf_us, mx, 100.0 * mx / buf_us, s_ph_n[p]);
    }
    logf_("peak voices: music %d, sfx %d, limiter min gain %.3f, dropped cmds %u\n", st->peak_music_voices,
          st->peak_sfx_voices, st->limiter_min_gain, st->cmd_dropped);

    // phase 2: real main-thread api under abuse, as uncapped game frames would do it
    audio_backend_set_hook(NULL);
    heap_mark();
    u32 under0 = bs.underruns;
    u64 call_ticks = 0, call_max = 0;
    u32 calls = 0, refused = 0;
    music_play(MUS_TITLE);
    int wind = sfx_loop(SFX_WIND, 0.5f, 1.0f);
    for (int f = 0; f < 600; f++) {
        if (f == 150) music_play(MUS_PAINT);
        if (f == 200) music_set_tempo(1.15f);
        if (f == 300) music_play(MUS_GLIDE);
        if (f == 400) { music_set_tempo(1.0f); music_play(MUS_RESULTS); }
        for (int k = 0; k < 24; k++) {
            u64 a = gettime();
            int h = sfx_play((SfxId)((f * 7 + k) % (SFX_COUNT - 1)), 0.5f, 0.9f + 0.01f * k, (k % 3) - 1.0f);
            u64 d = gettime() - a;
            call_ticks += d;
            if (d > call_max) call_max = d;
            calls++;
            if (h < 0) refused++;
        }
        sfx_loop_set(wind, 0.3f + 0.2f * (f % 60) / 60.0f, 0.9f + 0.3f * (f % 120) / 120.0f, ((f % 90) - 45) / 45.0f);
        audio_update();
        // every 4th frame skips vsync, like the uncapped autotest
        if (f & 3) VIDEO_WaitVSync();
    }
    sfx_stop(wind);
    music_stop(0.5f);
    for (int f = 0; f < 60; f++) VIDEO_WaitVSync();
    heap_check();
    audio_backend_stats(&bs);
    logf_("api stress: %u sfx_play calls, avg %.2f us, max %.2f us, %u coalesced/refused, underruns during stress %u\n",
          calls, ticks_to_microsecs(call_ticks) / (double)calls, (double)ticks_to_microsecs(call_max), refused,
          bs.underruns - under0);
    logf_("totals: %u buffers, render avg %.1f us, max %.1f us (buffer = %.0f us)\n", bs.buffers_rendered,
          ticks_to_microsecs(bs.render_ticks_total) / (double)bs.buffers_rendered, (double)ticks_to_microsecs(bs.render_ticks_max), buf_us);
    logf_("music_current after stop: %d\n", (int)music_current());

    // phase 2b: the music clock and the meter through the public api, sampled once per vsync.
    // 6 s at the written tempo, then 1.25x; the clock must be monotonic, run at bpm / 60 and
    // sit on a straight line against the timebase (it is interpolated at the speaker position)
    enum { CN = 720 };
    static float cb[CN];
    static u64 ct[CN];
    heap_mark();
    music_play(MUS_BUMPER);
    for (int f = 0; f < 60; f++) VIDEO_WaitVSync();
    float bpm = music_bpm(), lvl_min = 1, lvl_max = 0;
    int back = 0;
    for (int f = 0; f < CN; f++) {
        if (f == 360) music_set_tempo(1.25f);
        VIDEO_WaitVSync();
        ct[f] = gettime();
        cb[f] = music_beats();
        float l = audio_level();
        if (l < lvl_min) lvl_min = l;
        if (l > lvl_max) lvl_max = l;
        if (f > 0 && cb[f] < cb[f - 1]) back++;
    }
    double rate[2], resid[2];
    for (int seg = 0; seg < 2; seg++) {
        int a = seg ? 480 : 0, b = seg ? CN : 360, n = b - a;
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (int f = a; f < b; f++) {
            double x = ticks_to_microsecs(ct[f] - ct[a]) * 1e-6, y = cb[f];
            sx += x; sy += y; sxx += x * x; sxy += x * y;
        }
        double k = (n * sxy - sx * sy) / (n * sxx - sx * sx), c = (sy - k * sx) / n, worst = 0;
        for (int f = a; f < b; f++) {
            double x = ticks_to_microsecs(ct[f] - ct[a]) * 1e-6, e = fabs(cb[f] - (k * x + c));
            if (e > worst) worst = e;
        }
        rate[seg] = k * 60.0 / bpm;
        resid[seg] = worst / k * 1000.0;
    }
    music_stop(0.3f);
    float after_stop = music_beats(), bpm_stop = music_bpm();
    for (int f = 0; f < 240; f++) VIDEO_WaitVSync();
    float lvl_quiet = audio_level();
    music_set_tempo(1.0f);
    heap_check();
    logf_("clock: bpm %.1f, rate %.4f x written (tempo 1) and %.4f x (tempo 1.25), worst deviation %.2f / %.2f ms, "
          "%d backward steps, after stop beats %.2f bpm %.1f\n", bpm, rate[0], rate[1], resid[0], resid[1], back, after_stop, bpm_stop);
    logf_("level: %.4f..%.4f while playing, %.6f 4 s after stop\n", lvl_min, lvl_max, lvl_quiet);
    int clock_ok = back == 0 && fabs(rate[0] - 1) < 0.003 && fabs(rate[1] - 1.25) < 0.004 && resid[0] < 3 && resid[1] < 3
                   && after_stop == 0 && bpm_stop == 0 && lvl_min > 0.005f && lvl_quiet < 0.001f;
    logf_("clock: %s\n", clock_ok ? "PASS" : "FAIL");

    // phase 3: robustness gate. hundreds of hostile calls per second for ~30 s: invalid ids,
    // 0 / negative / huge / nan / inf parameters, music switch storms and stop/play races,
    // loop start/stop churn with stale handles. then everything must drain to zero voices.
    heap_mark();
    for (int f = 0; f < 90; f++) VIDEO_WaitVSync();
    audio_backend_stats(&bs);
    u32 under_s = bs.underruns;
    int lid = -1, lloop = 0, lstage = 0;
    int live0 = aud_debug_live_voices(&lid, &lloop, &lstage);
    u32 nan0 = st->nan_blocks, drop0 = st->cmd_dropped;
    aud_stats_reset_peaks();
    StressStats ss;
    memset(&ss, 0, sizeof ss);
    u64 smax = 0;
    for (u32 f = 0; f < 2400; f++) {
        u64 a = gettime();
        stress_step(f, &ss);
        u64 d = gettime() - a;
        if (d > smax) smax = d;
        audio_update();
        if (f & 3) VIDEO_WaitVSync();
    }
    int pm = st->peak_music_voices, ps = st->peak_sfx_voices;
    stress_finish(&ss);
    for (int f = 0; f < 600; f++) VIDEO_WaitVSync();   // the slowest one-shot at the minimum pitch
    int live1 = aud_debug_live_voices(&lid, &lloop, &lstage);
    heap_check();
    audio_backend_stats(&bs);
    u32 nan_n = st->nan_blocks - nan0, drop_n = st->cmd_dropped - drop0, under_n = bs.underruns - under_s;
    logf_("stress: %u sfx_play (%u refused), %u loops, %u loop_set, %u stops, %u music calls, max %.1f us per frame of calls\n",
          ss.plays, ss.refused, ss.loops_started, ss.loop_sets, ss.stops, ss.music_calls, (double)ticks_to_microsecs(smax));
    logf_("stress: live voices before %d, peak m%d s%d, after %d%s | nan blocks %u | dropped cmds %u | underruns %u\n",
          live0, pm, ps, live1, live1 ? " (LEAK)" : "", nan_n, drop_n, under_n);
    // the engine only allocates in audio_init, so after every phase the heap must be exactly where init left it
    size_t heap_end = pi_heap_used();
    logf_("heap after all phases: %.1f KB (%+ld bytes vs after init, %+ld inside the audio phases)\n", heap_end / 1024.0,
          (long)heap_end - (long)heap_init, s_phase_leak);
    int stress_ok = live1 == 0 && nan_n == 0 && under_n == 0 && s_phase_leak == 0;
    logf_("stress: %s\n", stress_ok ? "PASS" : "FAIL");
    int ok = stress_ok && clock_ok && init_ok && s_script_done && bs.underruns <= 2 && worst < buf_us;
    logf_("RESULT %s\n", ok ? "PASS" : "FAIL");
    if (s_log) fclose(s_log);
    SYS_ResetSystem(SYS_POWEROFF, 0, 0);
    return 0;
}
