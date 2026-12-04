// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "test.h"
#include "common.h"
#include "app.h"
#include "audio.h"
#include "gfx.h"
#include "mem.h"

#include <fat.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <ogc/stm.h>

#define MAX_KV 48
#define MAX_PENDING 8

static bool s_sd, s_active;
static char s_root[16] = "sd:/pebble";   // where saves live: the sd card, or usb on consoles without one
static FILE* s_log;
static char s_key[MAX_KV][160], s_val[MAX_KV][160];
static int s_nkv;
static char s_pending[MAX_PENDING][64];
static int s_npending, s_shots, s_fails;
static u8* s_cap;
static u8* s_rgb;
static u64 s_t0;
static double s_cpu_sum;
static float s_cpu_max;
static int s_slow_frames;
static u32 s_frames;
static int s_max_frames, s_shot_every;
static bool s_finish_req, s_finish_pass;
static u32 s_tris_max, s_draws_max;
static bool s_exempt;
static u32 s_digest = 2166136261u;   // fnv-1a offset basis
static u32 s_digest_bytes;
static int s_exempt_frames;
static double s_tris_sum;
static int s_over_tris, s_over_draws;
static char s_finish_reason[160];
static u32 s_unsafe_hash[160];
static int s_unsafe_n, s_unsafe_frames;
static bool s_unsafe_this_frame;
static int s_quiet, s_quiet_max;
static u32 s_quiet_at;
static char s_quiet_scene[24];

static void trim(char* s) {
    char* e = s + strlen(s);
    while (e > s && (e[-1] == '\r' || e[-1] == '\n' || e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
    char* b = s;
    while (*b == ' ' || *b == '\t') b++;
    if (b != s) memmove(s, b, strlen(b) + 1);
}

void test_init(void) {
    s_sd = fatInitDefault();
    if (!s_sd) return;
    // the wii mini has no sd slot, and some players keep homebrew on a usb drive
    {
        struct stat st;
        if (stat("sd:/", &st) != 0 && stat("usb:/", &st) == 0) snprintf(s_root, sizeof s_root, "usb:/pebble");
    }
    mkdir(s_root, 0777);
    FILE* f = fopen("sd:/pebble/autotest.txt", "r");
    if (!f) return;
    char line[160];
    while (fgets(line, sizeof line, f) && s_nkv < MAX_KV) {
        char* hash = strchr(line, '#');
        if (hash) *hash = 0;
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        snprintf(s_key[s_nkv], sizeof s_key[0], "%s", line);
        snprintf(s_val[s_nkv], sizeof s_val[0], "%s", eq + 1);
        trim(s_key[s_nkv]);
        trim(s_val[s_nkv]);
        s_nkv++;
    }
    fclose(f);
    s_active = true;
    mkdir("sd:/pebble/test", 0777);
    s_log = fopen("sd:/pebble/test/log.txt", "w");
    s_max_frames = test_get_int("max_frames", 60 * 60 * 6);
    s_shot_every = test_get_int("shot_every", 0);
    g_rng.s = (u32)test_get_int("seed", 1234);
    s_cap = pi_alloc(640 * 576 * 4, 32, "test capture");
    s_rgb = pi_alloc(640 * 576 * 3, 8, "test capture rgb");
    test_log("pebble isle autotest");
    test_log("aspect=%s efb=%dx%d", gfx_widescreen() ? "16:9" : "4:3", g_rmode->fbWidth, g_rmode->efbHeight);
    for (int i = 0; i < s_nkv; i++) test_log("script %s=%s", s_key[i], s_val[i]);
}

bool test_active(void) { return s_active; }

const char* test_get(const char* key, const char* def) {
    for (int i = 0; i < s_nkv; i++)
        if (!strcmp(s_key[i], key)) return s_val[i];
    return def;
}

int test_get_int(const char* key, int def) {
    const char* v = test_get(key, NULL);
    return v ? atoi(v) : def;
}

static bool s_log_dirty, s_in_frame;
static int s_spike_logs;

static void log_sync(void) {
    if (!s_log || !s_log_dirty) return;
    s_log_dirty = false;
    fflush(s_log);
    fsync(fileno(s_log));
}

void test_log(const char* fmt, ...) {
    if (!s_log) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    fprintf(s_log, "[%6u] %s\n", (unsigned)s_frames, buf);
    // reaching the card costs milliseconds, so inside a frame it happens once, at the end
    s_log_dirty = true;
    if (!s_in_frame) log_sync();
}

void test_expect(bool cond, const char* fmt, ...) {
    if (cond || !s_active) return;
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    s_fails++;
    test_log("EXPECT FAILED: %s", buf);
}

// each shot is close to a megabyte on a 256 mb card that also has to hold the log: past the cap a
// run fails loudly instead of filling the card and losing its own result line
#define MAX_SHOTS 240

// a menu flow visits every game: each match keeps ten of its own shots, so the run's shot budget
// goes to the flow itself rather than to whichever game captures the most
static int s_match_shots;
static float s_match_t;
static bool s_shot_from_flow, s_shots_muted;

void test_mute_shots(bool on) { s_shots_muted = on; }

void test_shot_flow(const char* name) {
    s_shot_from_flow = true;
    test_shot(name);
    s_shot_from_flow = false;
}

void test_shot(const char* name) {
    if (!s_active || s_npending >= MAX_PENDING || s_shots_muted) return;
    const Scene* sc = app_scene();
    if (!s_shot_from_flow && sc && !strcmp(sc->name, "match") && !strcmp(test_get("mode", ""), "flow")) {
        // every match is the same scene: a scene clock that went backwards means a new one
        if (app_scene_time() < s_match_t) s_match_shots = 0;
        s_match_t = app_scene_time();
        if (++s_match_shots > 10) return;
    }
    if (s_shots >= MAX_SHOTS) {
        if (s_shots == MAX_SHOTS) test_expect(false, "more than %d screenshots in one run; split the scenario", MAX_SHOTS);
        s_shots++;
        return;
    }
    snprintf(s_pending[s_npending++], sizeof s_pending[0], "%03d_%s", s_shots++, name);
}

void test_finish_now(bool pass, const char* reason);
void test_frame_begin(void) { s_t0 = gettime(); s_exempt = false; s_in_frame = true; }
void test_exempt_frame(void) { s_exempt = true; }

void test_unsafe_text(const char* text, float x, float y, float w) {
    if (!s_active) return;
    s_unsafe_this_frame = true;
    u32 h = 2166136261u;
    for (const char* p = text; *p; p++) h = (h ^ (u8)*p) * 16777619u;
    h ^= (u32)(int)y * 2654435761u;
    for (int i = 0; i < s_unsafe_n; i++)
        if (s_unsafe_hash[i] == h) return;
    if (s_unsafe_n >= ARRAY_LEN(s_unsafe_hash)) return;
    s_unsafe_hash[s_unsafe_n++] = h;
    const Scene* sc = app_scene();
    test_log("SAFE AREA: \"%.40s\" spans x %.0f..%.0f at y %.0f in scene %s", text, x, x + w, y, sc ? sc->name : "?");
}

void test_digest(const void* data, unsigned bytes) {
    if (!s_active) return;
    const u8* p = data;
    for (unsigned i = 0; i < bytes; i++) s_digest = (s_digest ^ p[i]) * 16777619u;
    s_digest_bytes += bytes;
}

// quantised so harmless float noise in the last bit can't mask or fake a mismatch
void test_digest_f32(float v) { s32 q = (s32)(v * 1024.0f); test_digest(&q, sizeof q); }
void test_digest_u32(unsigned v) { test_digest(&v, sizeof v); }

static void write_tga(const char* name, int w, int h) {
    char path[192];
    snprintf(path, sizeof path, "sd:/pebble/test/%.100s.tga", name);
    FILE* f = fopen(path, "wb");
    if (!f) { test_log("shot %s: open failed", name); return; }
    u8 hdr[18] = {0};
    hdr[2] = 2;
    hdr[12] = w & 255; hdr[13] = w >> 8;
    hdr[14] = h & 255; hdr[15] = h >> 8;
    hdr[16] = 24; hdr[17] = 0x20;
    fwrite(hdr, 1, 18, f);
    fwrite(s_rgb, 1, w * h * 3, f);
    fclose(f);
    test_log("shot %s", name);
}

void test_capture_efb(void) {
    if (!s_active) return;
    float ms = ticks_to_microsecs(gettime() - s_t0) / 1000.0f;
    if (s_exempt) {
        s_exempt_frames++;
    } else {
        s_cpu_sum += ms;
        // name the frames that set a new worst case, so a budget failure points at its cause
        if (ms > s_cpu_max && ms > 8.0f && s_spike_logs < 16) {
            s_spike_logs++;
            const Scene* sc = app_scene();
            test_log("slow frame: %.2f ms in scene %s (%u triangles, %u draws so far)", ms, sc ? sc->name : "?",
                     (unsigned)gfx_tris_last_frame(), (unsigned)gfx_draws_last_frame());
        }
        if (ms > s_cpu_max) s_cpu_max = ms;
        if (ms > 15.0f) s_slow_frames++;
    }
    if (!s_npending) return;

    int w = g_rmode->fbWidth, h = g_rmode->efbHeight;
    u32 size = w * h * 4;
    GX_SetTexCopySrc(0, 0, w, h);
    GX_SetTexCopyDst(w, h, GX_TF_RGBA8, GX_FALSE);
    DCInvalidateRange(s_cap, size);
    GX_CopyTex(s_cap, GX_FALSE);
    GX_PixModeSync();
    GX_DrawDone();
    DCInvalidateRange(s_cap, size);
    // untile rgba8: 4x4 blocks of 32 bytes AR then 32 bytes GB; tga wants bgr
    const u8* src = s_cap;
    for (int by = 0; by < h; by += 4)
        for (int bx = 0; bx < w; bx += 4) {
            for (int i = 0; i < 16; i++) {
                int x = bx + (i & 3), y = by + (i >> 2);
                u8* d = s_rgb + (y * w + x) * 3;
                d[2] = src[i * 2 + 1];
                d[1] = src[32 + i * 2];
                d[0] = src[32 + i * 2 + 1];
            }
            src += 64;
        }
    for (int i = 0; i < s_npending; i++) write_tga(s_pending[i], w, h);
    s_npending = 0;
}

// real-wii budget (broadway 729 mhz, hollywood). dolphin's cpu timing is only an
// estimate, so the cpu limits keep ~2.5x headroom
#define BUDGET_TRIS 60000
#define BUDGET_DRAWS 1200
#define BUDGET_CPU_AVG_MS 6.0
#define BUDGET_CPU_MAX_MS 12.0
// a retail wii leaves a program about 19 mb of mem1 and 52 mb of mem2; the game may use just over half
#define BUDGET_HEAP_KB (40 * 1024)

void test_frame_end(void) {
    if (!s_active) return;
    s_in_frame = false;
    log_sync();
    u32 tris = gfx_tris_last_frame(), draws = gfx_draws_last_frame();
    s_tris_sum += tris;
    if (tris > s_tris_max) s_tris_max = tris;
    if (draws > s_draws_max) s_draws_max = draws;
    if (tris > BUDGET_TRIS) s_over_tris++;
    if (draws > BUDGET_DRAWS) s_over_draws++;
    if (s_unsafe_this_frame) s_unsafe_frames++;
    s_unsafe_this_frame = false;
    // silence: only a loading frame may be quiet. the first two seconds cover audio start-up
    bool quiet = audio_level() < 0.002f && !s_exempt && s_frames > 120;
    s_quiet = quiet ? s_quiet + 1 : 0;
    if (s_quiet > s_quiet_max) {
        s_quiet_max = s_quiet;
        s_quiet_at = s_frames;
        const Scene* sc = app_scene();
        snprintf(s_quiet_scene, sizeof s_quiet_scene, "%s", sc ? sc->name : "?");
    }
    if (s_finish_req) test_finish_now(s_finish_pass, s_finish_reason[0] ? s_finish_reason : NULL);
    s_frames++;
    if (s_shot_every > 0 && s_frames % s_shot_every == 0) {
        char n[32];
        snprintf(n, sizeof n, "t%05u", (unsigned)s_frames);
        test_shot(n);
    }
    if ((int)s_frames >= s_max_frames) test_finish(false, "max_frames reached before the scenario finished");
}

// deferred to the end of the frame so shots requested this frame still get captured
void test_finish(bool pass, const char* reason) {
    if (!s_active || s_finish_req) return;
    s_finish_req = true;
    s_finish_pass = pass;
    snprintf(s_finish_reason, sizeof s_finish_reason, "%s", reason ? reason : "");
}

void test_finish_now(bool pass, const char* reason) {
    if (!s_active) return;
    test_log("frames=%u cpu_avg=%.2fms cpu_max=%.2fms slow_frames(>15ms)=%d",
             (unsigned)s_frames, s_frames ? s_cpu_sum / s_frames : 0.0, s_cpu_max, s_slow_frames);
    unsigned heap_kb = (unsigned)(pi_heap_used() / 1024), peak_kb = (unsigned)(pi_heap_peak() / 1024);
    test_log("memory: heap %u KB now, %u KB peak (limit %d KB)", heap_kb, peak_kb, BUDGET_HEAP_KB);
    int budget_frames = (int)s_frames - s_exempt_frames;
    double cpu_avg = budget_frames > 0 ? s_cpu_sum / budget_frames : 0.0;
    // a 50 hz frame lasts longer and sometimes carries two simulation steps
    double hz_scale = 60.0 / gfx_refresh_hz();
    double lim_avg = BUDGET_CPU_AVG_MS * hz_scale, lim_max = BUDGET_CPU_MAX_MS * hz_scale;
    float hz = (float)gfx_refresh_hz();
    test_log("display %d hz; text outside the title-safe area: %d distinct, on %d frames", gfx_refresh_hz(), s_unsafe_n, s_unsafe_frames);
    test_log("sound: longest quiet stretch %.1f s, ending at frame %u in scene %s", s_quiet_max / hz, (unsigned)s_quiet_at,
             s_quiet_max ? s_quiet_scene : "-");
    test_log("loading frames excluded from cpu budget: %d", s_exempt_frames);
    test_log("budget: tris avg=%.0f max=%u (limit %d), draws max=%u (limit %d), cpu avg=%.2fms (limit %.1f) max=%.2fms (limit %.1f)",
             s_frames ? s_tris_sum / s_frames : 0.0, (unsigned)s_tris_max, BUDGET_TRIS, (unsigned)s_draws_max, BUDGET_DRAWS,
             cpu_avg, lim_avg, s_cpu_max, lim_max);
    if (strcmp(test_get("budget", "on"), "off")) {
        test_expect(s_over_tris == 0, "BUDGET: %d frames over %d triangles (max %u)", s_over_tris, BUDGET_TRIS, (unsigned)s_tris_max);
        test_expect(s_over_draws == 0, "BUDGET: %d frames over %d draw calls (max %u)", s_over_draws, BUDGET_DRAWS, (unsigned)s_draws_max);
        test_expect(cpu_avg <= lim_avg, "BUDGET: cpu avg %.2fms over %.1fms", cpu_avg, lim_avg);
        test_expect(s_cpu_max <= lim_max, "BUDGET: cpu max %.2fms over %.1fms", s_cpu_max, lim_max);
        // matches and the menu flow must never fall silent; other test scenes only report it
        const char* mode = test_get("mode", "");
        bool strict = !strcmp(test_get("silence", ""), "fail") || !strcmp(mode, "game") || !strcmp(mode, "flow");
        if (strict && strcmp(test_get("silence", ""), "allow"))
            test_expect(s_quiet_max <= (int)(1.5f * hz), "SILENCE: %.1f s with no sound, ending at frame %u in scene %s",
                        s_quiet_max / hz, (unsigned)s_quiet_at, s_quiet_scene);
        // the same scenes keep every word inside the title-safe area (a tv may crop the rest)
        if (strict && strcmp(test_get("safe_area", ""), "allow"))
            test_expect(s_unsafe_frames == 0, "SAFE AREA: text outside the title-safe area on %d frames (%d distinct)", s_unsafe_frames,
                        s_unsafe_n);
        test_expect(peak_kb <= BUDGET_HEAP_KB, "BUDGET: heap peak %u KB over %d KB", peak_kb, BUDGET_HEAP_KB);
    }
    if (s_fails) pass = false;
    test_log("digest=%08x over %u bytes", (unsigned)s_digest, (unsigned)s_digest_bytes);
    test_log("expect_failures=%d", s_fails);
    test_log("RESULT %s%s%s", pass ? "PASS" : "FAIL", reason ? ": " : "", reason ? reason : "");
    log_sync();
    fclose(s_log);
    s_log = NULL;
    fatUnmount("sd:");
    // ask the power controller directly and halt. SYS_ResetSystem tears subsystems down first,
    // and their callbacks firing late in that window crashed or hung runs after a clean finish
    STM_ShutdownToStandby();
    u32 level;
    _CPU_ISR_Disable(level);
    (void)level;
    for (;;) {}
}

bool storage_available(void) { return s_sd; }

static void storage_path(char* out, int size, const char* name) { snprintf(out, size, "%s/%.60s", s_root, name); }

int storage_read(const char* name, void* buf, int max) {
    if (!s_sd) return 0;
    char path[96];
    storage_path(path, sizeof path, name);
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    int n = fread(buf, 1, max, f);
    fclose(f);
    return n;
}

static bool write_file(const char* path, const void* buf, int len) {
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(buf, 1, len, f) == (size_t)len;
    ok = fflush(f) == 0 && ok;
    fsync(fileno(f));
    // a full card can report its error only when the file is closed
    return fclose(f) == 0 && ok;
}

bool storage_write(const char* name, const void* buf, int len) {
    if (!s_sd) return false;
    char path[96];
    storage_path(path, sizeof path, name);
    return write_file(path, buf, len);
}

void storage_remove(const char* name) {
    if (!s_sd) return;
    char path[96];
    storage_path(path, sizeof path, name);
    remove(path);
}

// the new data is written beside the old file and only swapped in once it is complete, and the
// old file is kept as the backup. whenever power is lost, either the file or the backup is whole
bool storage_write_safe(const char* name, const char* backup, const void* buf, int len) {
    if (!s_sd) return false;
    char path[96], bak[96], tmp[104];
    storage_path(path, sizeof path, name);
    storage_path(bak, sizeof bak, backup);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (!write_file(tmp, buf, len)) { remove(tmp); return false; }
    remove(bak);
    rename(path, bak);   // fails harmlessly when there is no previous file
    return rename(tmp, path) == 0;
}
