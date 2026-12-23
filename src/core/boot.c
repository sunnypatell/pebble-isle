// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// boot splash: an animated author card and wordmark while the engine loads in stages
#include "boot.h"
#include "app.h"
#include "audio.h"
#include "draw2d.h"
#include "fx.h"
#include "input.h"
#include "mem.h"
#include "pebs.h"
#include "progress.h"
#include "save.h"
#include "storage.h"
#include "test.h"
#include "version.h"
#include "world.h"

#include <ogc/lwp_watchdog.h>

// a stage is either one call (fn) or a step function called once per frame until it returns true
// ms: about what it takes on a console, for the loading line
typedef struct { const char* name; void (*fn)(void); bool (*step)(void); int ms; } Stage;

static void load_save(void) {
    save_load();
    progress_catch_up();
    input_rumble_enable(g_save.rumble);
    gfx_steady(g_save.steady);
    colors_set(g_save.colors);
    audio_set_volume(g_save.music_vol / 10.0f, g_save.sfx_vol / 10.0f);
}

// a usb drive may still have been spinning up when the save was first asked for
static void late_drive(void) {
    if (storage_retry()) load_save();
}

static const Stage STAGES[] = {
    {"save", load_save, NULL, 5}, {"effects", fx_init, NULL, 3}, {"characters", NULL, pebs_init_step, 1500}, {"island", NULL, world_init_step, 4200},
    {"ground detail", NULL, world_clutter_init_step, 700},
    {"late drive", late_drive, NULL, 5}, {"island life", world_life_init, NULL, 50},   // the miis on it walk the island
};
#define NSTAGES ARRAY_LEN(STAGES)

static const Scene* s_next;
static int s_stage;
static bool s_fast, s_sound_ready;
static float s_done_t = -1;     // when the wordmark starts to leave
static float s_line;             // the loading line as drawn, 0..1
static u64 s_sound_t0;
static size_t s_sound_h0;

// sound comes up in slices from the very first frame, so the splash has its own cues and
// nothing ever stalls on it
static void sound_step(void) {
    if (s_sound_ready) return;
    if (!s_sound_t0) { s_sound_t0 = gettime(); s_sound_h0 = pi_heap_used(); }
    // a loading frame: most of it is time handed to the synthesis worker, not work of its own
    test_exempt_frame();
    if (!audio_init_step()) return;
    s_sound_ready = true;
    test_log("boot: sound loaded over %.1f ms, %u KB", ticks_to_microsecs(gettime() - s_sound_t0) / 1000.0f,
             (unsigned)((pi_heap_used() - s_sound_h0) / 1024));
}

static u64 s_stage_ticks;
static size_t s_stage_h0;
static int s_stage_calls;

// one call's worth of the stage; true once the stage is complete
static bool run_stage(int i) {
    if (s_stage_calls == 0) { s_stage_ticks = 0; s_stage_h0 = pi_heap_used(); }
    u64 t0 = gettime();
    test_exempt_frame();
    bool done = true;
    if (STAGES[i].step) done = STAGES[i].step();
    else STAGES[i].fn();
    s_stage_ticks += gettime() - t0;
    s_stage_calls++;
    if (!done) return false;
    test_log("boot: %s loaded in %.1f ms over %d frame%s, %u KB", STAGES[i].name, ticks_to_microsecs(s_stage_ticks) / 1000.0f,
             s_stage_calls, s_stage_calls == 1 ? "" : "s", (unsigned)((pi_heap_used() - s_stage_h0) / 1024));
    s_stage_calls = 0;
    return true;
}

static float progress(void) {
    float all = 0, got = 0;
    for (int i = 0; i < (int)NSTAGES; i++) {
        all += STAGES[i].ms;
        if (i < s_stage) got += STAGES[i].ms;
        else if (i == s_stage && s_stage_calls) got += minf(ticks_to_microsecs(s_stage_ticks) / 1000.0f, STAGES[i].ms);
    }
    return got / all;
}

static void enter(void) {
    s_stage = 0;
    s_done_t = -1;
    s_line = 0;
    // automated runs skip the animation unless the splash itself is under test
    s_fast = test_active() && strcmp(test_get("mode", ""), "splash");
}

static void update(void) {
    float t = app_scene_time();
    if (s_fast) {
        test_exempt_frame();
        while (!s_sound_ready) sound_step();
        while (s_stage < (int)NSTAGES)
            if (run_stage(s_stage)) s_stage++;
        app_mark_ready();
        app_goto_instant(s_next);
        return;
    }
    sound_step();
    // heavy loading waits for the static hold after the name reveal, so a stall can't stutter motion
    if (s_stage < (int)NSTAGES && t > 1.45f) {
        // it gets most of the frame once the sound worker no longer needs its share
        u64 t0 = gettime(), budget = microsecs_to_ticks(s_sound_ready ? 11000 : 0);
        do {
            if (run_stage(s_stage)) s_stage++;
        } while (s_stage < (int)NSTAGES && gettime() - t0 < budget);
        if (s_stage == (int)NSTAGES) app_mark_ready();
    }
    // the logo sting is among the first sounds built, so it is ready as the line draws in
    if (fabsf(t - 0.15f) < DT * 0.5f) sfx_play(SFX_STING, 0.8f, 1.0f, 0);
    if (t > 2.3f && s_stage > 0) music_play(MUS_TITLE);   // the save is in, so at the player's volume
    bool loaded = s_stage == (int)NSTAGES && s_sound_ready;
    if (t > 2.45f) s_line = approach(s_line, progress(), loaded ? 9.0f : 5.0f);
    if (loaded && s_done_t < 0 && t > 3.25f && s_line > 0.995f) s_done_t = t;
    bool skip = loaded && t > 1.2f && input_any_down(BTN_A | BTN_PLUS) >= 0;
    if (test_active()) {
        static const float shots[] = {0.45f, 1.0f, 1.6f, 2.6f, 4.0f, 5.5f};
        static const char* names[] = {"splash_line", "splash_author", "splash_glint", "splash_wordmark", "splash_half", "splash_late"};
        for (int i = 0; i < ARRAY_LEN(shots); i++)
            if (fabsf(t - shots[i]) < DT * 0.5f) test_shot(names[i]);
    }
    if (skip || (s_done_t > 0 && t > s_done_t + 0.35f)) {
        if (test_active() && !strcmp(test_get("mode", ""), "splash")) { test_finish(true, NULL); return; }
        app_goto(s_next);
    }
}

static void text_spaced(const char* s, float cx, float y, float size, float track, GXColor c) {
    // letter-spaced caps for the small labels
    float w = 0;
    char ch[2] = {0, 0};
    for (const char* p = s; *p; p++) { ch[0] = *p; w += text_width(ch, size) + track; }
    float x = cx - (w - track) * 0.5f;
    for (const char* p = s; *p; p++) {
        ch[0] = *p;
        text_draw(ch, x, y, size, ALIGN_LEFT, c, NO_OUTLINE);
        x += text_width(ch, size) + track;
    }
}

static void draw(void) {
    float t = app_scene_time();
    float W = UI_W, H = UI_H, cx = W * 0.5f, cy = H * 0.5f;
    gfx_clear_color(rgb(7, 11, 22));
    d2_begin();
    d2_rect_grad(0, 0, W, H, rgb(10, 18, 38), rgb(5, 8, 18));
    // slow drifting light, kept very low so it reads as depth rather than decoration
    for (int i = 0; i < 3; i++) {
        float px = cx + sinf(t * 0.21f + i * 2.1f) * W * 0.32f, py = cy + cosf(t * 0.17f + i * 1.3f) * H * 0.22f;
        d2_circle_grad(px, py, 230 + i * 40, rgba(41, 120, 236, 26), rgba(41, 120, 236, 0));
    }

    // phase a: author card
    float a_out = 1 - smoothstep(2.05f, 2.35f, t);
    float line = ease_in_out(saturate((t - 0.15f) / 0.55f));
    if (a_out > 0) {
        float lw = 360 * line;
        d2_rect(cx - lw * 0.5f, cy - 1, lw, 2, with_alpha(rgb(41, 182, 236), a_out));
        float by = ease_out_cubic(saturate((t - 0.55f) / 0.5f));
        text_font(FONT_UI);
        text_spaced("A GAME BY", cx, cy - 30 + (1 - by) * 10, 17, 7, with_alpha(WHITE, 0.72f * by * a_out));
        // name revealed with a left-to-right wipe, then a glint passes over it
        float wipe = ease_out_cubic(saturate((t - 0.75f) / 0.6f));
        text_font(FONT_DISPLAY);
        float nw = text_width(PI_AUTHOR, 66), nx = cx - nw * 0.5f, ny = cy + 40;
        float sx = g_rmode->fbWidth / UI_W, sy = g_rmode->efbHeight / UI_H;
        int shown = (int)((nw + 20) * wipe * sx);
        if (shown > 0) {
            GX_SetScissor((int)((nx - 10) * sx), 0, shown, g_rmode->efbHeight);
            text_draw(PI_AUTHOR, cx, ny, 66, ALIGN_CENTER, with_alpha(rgb(236, 242, 252), a_out), NO_OUTLINE);
        }
        float g = saturate((t - 1.35f) / 0.7f);
        if (g > 0 && g < 1) {
            float gx = nx - 40 + (nw + 80) * ease_in_out(g);
            GX_SetScissor((int)(gx * sx), (int)((ny - 40) * sy), (int)(26 * sx), (int)(80 * sy));
            text_draw(PI_AUTHOR, cx, ny, 66, ALIGN_CENTER, with_alpha(WHITE, a_out), NO_OUTLINE);
        }
        GX_SetScissor(0, 0, g_rmode->fbWidth, g_rmode->efbHeight);
    }

    // phase b: wordmark
    float b_in = ease_out_cubic(saturate((t - 2.3f) / 0.6f));
    float b_out = s_done_t > 0 ? 1 - smoothstep(0, 0.35f, t - s_done_t) : 1;
    float b = b_in * b_out;
    if (b > 0) {
        text_font(FONT_DISPLAY);
        float ww = text_width(PI_TITLE, 104);
        // the line under the name fills as the island loads
        float lx = cx - ww * 0.5f - 8, lw = ww * 0.62f;
        d2_skew_rect(lx, cy + 42, lw, 7, 6, with_alpha(WHITE, 0.10f * b));
        if (s_line > 0.01f) d2_skew_rect(lx, cy + 42, lw * s_line, 7, 6, with_alpha(rgb(41, 182, 236), b));
        text_draw_shadowed(PI_TITLE, cx, cy - 8 + (1 - b_in) * 14, 104, ALIGN_CENTER, with_alpha(WHITE, b), NO_OUTLINE);
        text_font(FONT_UI);
        text_spaced("PARTY GAMES", cx + ww * 0.5f - 70, cy + 46, 15, 5, with_alpha(WHITE, 0.7f * b));
    }
    text_font(FONT_UI);

    text_draw(PI_COPYRIGHT, cx, UI_H - UI_SAFE_Y - 10, 13, ALIGN_CENTER, with_alpha(WHITE, 0.38f * saturate(t / 0.8f) * b_out), NO_OUTLINE);
}

static const Scene scene_boot = {"boot", enter, update, draw, NULL};

void boot_start(const Scene* next) {
    s_next = next;
    app_start(&scene_boot);
}
