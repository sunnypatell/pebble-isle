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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <sys/stat.h>

#include "../../src/core/audio.h"
#include "../../src/core/audio_backend.h"
// the robustness phase drives the real public api, not the engine directly
#define ST_SFX_PLAY(id, v, p, pn) sfx_play((id), (v), (p), (pn))
#define ST_SFX_STOP(h) sfx_stop(h)
#define ST_SFX_LOOP(id, v, p) sfx_loop((id), (v), (p))
#define ST_SFX_LOOP_SET(h, v, p, pn) sfx_loop_set((h), (v), (p), (pn))
#define ST_MUSIC_PLAY(id) music_play(id)
#define ST_MUSIC_STOP(f) music_stop(f)
#define ST_TEMPO(s) music_set_tempo(s)
#define ST_VOLUME(m, s) audio_set_volume((m), (s))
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

static volatile int s_script_done;
static volatile int s_cur_phase;
static u64 s_ph_ticks[PH_COUNT], s_ph_max[PH_COUNT];
static u32 s_ph_n[PH_COUNT];

static void hook(uint32_t n, uint64_t last) {
    // attribute the previous buffer's cost to the phase it was rendered in
    if (n > 0) {
        s_ph_ticks[s_cur_phase] += last;
        s_ph_n[s_cur_phase]++;
        if (last > s_ph_max[s_cur_phase]) s_ph_max[s_cur_phase] = last;
    }
    if (s_script_done) return;
    // buffer 0 is asnd's silent primer, so script buffer k is backend buffer k + 1
    if (n == 1) script_init();
    if (!script_step(n - 1)) { s_script_done = 1; s_cur_phase = PH_END; return; }
    s_cur_phase = ts_phase;
}

// init profile: engine stages report through g_aud_prof
static char s_pf_name[64][8];
static u64 s_pf_t[64];
static int s_pf_n;
static void prof(const char* stage) {
    if (s_pf_n >= 64) return;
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
    audio_backend_set_hook(hook);
    g_aud_prof = prof;
    u64 t0 = gettime();
    audio_init();
    u64 t_init = gettime() - t0;
    g_aud_prof = NULL;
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
                if (ticks_to_microsecs(dt) > 8000) logf_("    sfx %-10s %6.1f ms\n", k_sfx_names[atoi(s_pf_name[i] + 3)], ticks_to_microsecs(dt) / 1000.0);
                continue;
            }
            logf_("  init %-8s %7.1f ms\n", s_pf_name[i], ticks_to_microsecs(dt) / 1000.0);
        }
        logf_("  init sfx(all) %7.1f ms\n", ticks_to_microsecs(sfx) / 1000.0);
    }
    logf_("memory %.1f KB total: instruments+drums %.1f KB, sfx %.1f KB, songs %.1f KB, fx+voices %.1f KB\n",
          st->mem_total / 1024.0, st->mem_samples / 1024.0, st->mem_sfx / 1024.0, st->mem_songs / 1024.0, st->mem_fx / 1024.0);

    // phase 1: deterministic script on the audio thread
    u32 frames = 0;
    while (!s_script_done && frames < 60 * 240) { VIDEO_WaitVSync(); frames++; }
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
        logf_("  cpu %-8s avg %7.1f us/buf = %5.2f%%  max %7.1f us = %5.2f%%  (%u bufs)\n", k_phase_names[p], avg,
              100.0 * avg / buf_us, mx, 100.0 * mx / buf_us, s_ph_n[p]);
    }
    logf_("peak voices: music %d, sfx %d, limiter min gain %.3f, dropped cmds %u\n", st->peak_music_voices,
          st->peak_sfx_voices, st->limiter_min_gain, st->cmd_dropped);

    // phase 2: real main-thread api under abuse, as uncapped game frames would do it
    audio_backend_set_hook(NULL);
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
    audio_backend_stats(&bs);
    logf_("api stress: %u sfx_play calls, avg %.2f us, max %.2f us, %u coalesced/refused, underruns during stress %u\n",
          calls, ticks_to_microsecs(call_ticks) / (double)calls, (double)ticks_to_microsecs(call_max), refused,
          bs.underruns - under0);
    logf_("totals: %u buffers, render avg %.1f us, max %.1f us (buffer = %.0f us)\n", bs.buffers_rendered,
          ticks_to_microsecs(bs.render_ticks_total) / (double)bs.buffers_rendered, (double)ticks_to_microsecs(bs.render_ticks_max), buf_us);
    logf_("music_current after stop: %d\n", (int)music_current());

    // phase 3: robustness gate. hundreds of hostile calls per second for ~30 s: invalid ids,
    // 0 / negative / huge / nan / inf parameters, music switch storms and stop/play races,
    // loop start/stop churn with stale handles. then everything must drain to zero voices.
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
    audio_backend_stats(&bs);
    u32 nan_n = st->nan_blocks - nan0, drop_n = st->cmd_dropped - drop0, under_n = bs.underruns - under_s;
    logf_("stress: %u sfx_play (%u refused), %u loops, %u loop_set, %u stops, %u music calls, max %.1f us per frame of calls\n",
          ss.plays, ss.refused, ss.loops_started, ss.loop_sets, ss.stops, ss.music_calls, (double)ticks_to_microsecs(smax));
    logf_("stress: live voices before %d, peak m%d s%d, after %d%s | nan blocks %u | dropped cmds %u | underruns %u\n",
          live0, pm, ps, live1, live1 ? " (LEAK)" : "", nan_n, drop_n, under_n);
    int stress_ok = live1 == 0 && nan_n == 0 && under_n == 0;
    logf_("stress: %s\n", stress_ok ? "PASS" : "FAIL");
    int ok = stress_ok && s_script_done && bs.underruns <= 2 && worst < buf_us;
    logf_("RESULT %s\n", ok ? "PASS" : "FAIL");
    if (s_log) fclose(s_log);
    SYS_ResetSystem(SYS_POWEROFF, 0, 0);
    return 0;
}
