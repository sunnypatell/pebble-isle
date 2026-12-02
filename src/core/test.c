// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "test.h"
#include "common.h"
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
    mkdir("sd:/pebble", 0777);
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

void test_log(const char* fmt, ...) {
    if (!s_log) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    fprintf(s_log, "[%6u] %s\n", (unsigned)s_frames, buf);
    fflush(s_log);
    fsync(fileno(s_log));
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

void test_shot(const char* name) {
    if (!s_active || s_npending >= MAX_PENDING) return;
    snprintf(s_pending[s_npending++], sizeof s_pending[0], "%03d_%s", s_shots++, name);
}

void test_finish_now(bool pass, const char* reason);
void test_frame_begin(void) { s_t0 = gettime(); s_exempt = false; }
void test_exempt_frame(void) { s_exempt = true; }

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
    u32 tris = gfx_tris_last_frame(), draws = gfx_draws_last_frame();
    s_tris_sum += tris;
    if (tris > s_tris_max) s_tris_max = tris;
    if (draws > s_draws_max) s_draws_max = draws;
    if (tris > BUDGET_TRIS) s_over_tris++;
    if (draws > BUDGET_DRAWS) s_over_draws++;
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
    test_log("loading frames excluded from cpu budget: %d", s_exempt_frames);
    test_log("budget: tris avg=%.0f max=%u (limit %d), draws max=%u (limit %d), cpu avg=%.2fms (limit %.1f) max=%.2fms (limit %.1f)",
             s_frames ? s_tris_sum / s_frames : 0.0, (unsigned)s_tris_max, BUDGET_TRIS, (unsigned)s_draws_max, BUDGET_DRAWS,
             cpu_avg, BUDGET_CPU_AVG_MS, s_cpu_max, BUDGET_CPU_MAX_MS);
    if (strcmp(test_get("budget", "on"), "off")) {
        test_expect(s_over_tris == 0, "BUDGET: %d frames over %d triangles (max %u)", s_over_tris, BUDGET_TRIS, (unsigned)s_tris_max);
        test_expect(s_over_draws == 0, "BUDGET: %d frames over %d draw calls (max %u)", s_over_draws, BUDGET_DRAWS, (unsigned)s_draws_max);
        test_expect(cpu_avg <= BUDGET_CPU_AVG_MS, "BUDGET: cpu avg %.2fms over %.1fms", cpu_avg, BUDGET_CPU_AVG_MS);
        test_expect(s_cpu_max <= BUDGET_CPU_MAX_MS, "BUDGET: cpu max %.2fms over %.1fms", s_cpu_max, BUDGET_CPU_MAX_MS);
        test_expect(peak_kb <= BUDGET_HEAP_KB, "BUDGET: heap peak %u KB over %d KB", peak_kb, BUDGET_HEAP_KB);
    }
    if (s_fails) pass = false;
    test_log("digest=%08x over %u bytes", (unsigned)s_digest, (unsigned)s_digest_bytes);
    test_log("expect_failures=%d", s_fails);
    test_log("RESULT %s%s%s", pass ? "PASS" : "FAIL", reason ? ": " : "", reason ? reason : "");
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

int storage_read(const char* name, void* buf, int max) {
    if (!s_sd) return 0;
    char path[192];
    snprintf(path, sizeof path, "sd:/pebble/%s", name);
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    int n = fread(buf, 1, max, f);
    fclose(f);
    return n;
}

bool storage_write(const char* name, const void* buf, int len) {
    if (!s_sd) return false;
    char path[160], tmp[168];
    snprintf(path, sizeof path, "sd:/pebble/%s", name);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE* f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(buf, 1, len, f) == (size_t)len;
    fclose(f);
    if (!ok) return false;
    remove(path);
    return rename(tmp, path) == 0;
}
