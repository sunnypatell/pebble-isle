// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "app.h"
#include "audio.h"
#include "draw2d.h"
#include "fx.h"
#include "input.h"
#include "storage.h"
#include "test.h"
#include "world.h"

#include <stdlib.h>

static const Scene* s_cur;
static const Scene* s_next;
static float s_fade;          // 0 = clear, 1 = black
static int s_fade_dir;        // 1 fading out, -1 fading in
static u32 s_frames, s_scene_frames;
static u32 s_refresh;         // the refresh that game time has reached
static volatile bool s_power, s_reset;
static bool s_ready, s_screensaver, s_leaving;
static bool s_booted, s_back; // past the splash; the switch in progress is a step back

void app_mark_ready(void) { s_ready = true; }

static void on_power(void) { s_power = true; }
static void on_reset(u32 irq, void* ctx) { s_reset = true; }
static void on_wpad_power(s32 chan) { s_power = true; }

const Scene* app_scene(void) { return s_cur; }
bool  app_transitioning(void) { return s_fade_dir != 0; }
float app_time(void) { return s_frames * DT; }
u32   app_steps(void) { return s_frames; }
float app_scene_time(void) { return s_scene_frames * DT; }

static void enter(const Scene* s) {
    input_rumble_stop();   // loading a scene would hold the motor on
    if (s_cur && s_cur->leave) s_cur->leave();
    s_cur = s;
    s_scene_frames = 0;
    test_exempt_frame();
    if (test_active()) test_log("scene -> %s", s->name);
    if (s->enter) s->enter();
    world_time_settle();   // once for the scene left and the one entered, while the picture is black
    world_life_settle();
    s_refresh = gfx_refreshes();
}

void app_goto_instant(const Scene* s) { s_next = NULL; s_fade_dir = 0; s_fade = 0; enter(s); }

void app_goto(const Scene* s) {
    if (s_fade_dir == 1 && s_next == s) return;
    if (s_fade_dir != 1) s_back = input_any_down(BTN_B | BTN_HOME) >= 0;
    s_next = s;
    s_fade_dir = 1;
}

void app_quit(void) {
    if (s_leaving) return;
    s_leaving = true;
    s_fade_dir = 1;
    audio_set_volume(0, 0);
}

// the loader must not inherit our picture, a buzzing remote or a half-written card
static void shut_down(void) {
    VIDEO_SetBlack(true);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    input_rumble_stop();
    if (s_cur->leave) s_cur->leave();
    audio_set_volume(0, 0);          // a match turns it back up on its way out
    storage_close();
}

// one fixed 1/60 s step of everything that moves
static void step(void) {
    // clocks advance at the start of a step (not the first), so update and draw of one frame agree
    static bool stepped;
    if (stepped) { s_frames++; s_scene_frames++; }
    stepped = true;
    // world and effects animate only once the boot splash has loaded them
    if (s_ready) { world_update(); world_life_update(); }
    if (s_fade_dir == 1) {
        s_fade += DT / 0.22f;
        if (s_fade >= 1 && s_leaving) { shut_down(); exit(0); }
        if (s_fade >= 1) { s_fade = 1; enter(s_next); s_next = NULL; s_fade_dir = -1; }
    } else if (s_fade_dir == -1) {
        s_fade -= DT / 0.28f;
        if (s_fade <= 0) { s_fade = 0; s_fade_dir = 0; s_booted = true; }
    }
    if (s_cur->update && s_fade_dir != 1) s_cur->update();
    if (s_ready) fx_update();
}

// an angled panel crosses the picture, over the old scene and off the new one, the other way on a step back.
// the splash and the way out fade instead
static void draw_switch(void) {
    d2_begin();
    if (!s_booted || s_leaving) {
        d2_rect(0, 0, UI_W, UI_H, rgba(16, 20, 42, (u8)(ease_in_out(s_fade) * 255)));
        return;
    }
    const float sk = 124, far = 40;
    bool in = s_fade_dir == 1, left = in != s_back;
    // across a little early: the last picture before the switch stays up while the next scene loads
    float e = smoothstep(0, 1, in ? s_fade / 0.86f : 1 - s_fade), x = lerpf(-sk - far, UI_W + far, s_back ? 1 - e : e);
    GXColor top = rgb(27, 35, 62), low = rgb(14, 18, 36), blue = rgb(41, 182, 236);
    if (left) d2_skew_rect_grad(-sk - far, 0, x + sk + far, UI_H, sk, top, low);
    else d2_skew_rect_grad(x, 0, UI_W + far - x, UI_H, sk, top, low);
    d2_skew_rect(left ? x : x - 12, 0, 12, UI_H, sk, blue);
    d2_skew_rect(left ? x + 21 : x - 26, 0, 5, UI_H, sk, WHITE);
}

// the console's burn-in reduction setting: after five quiet minutes the picture dims until
// someone touches a remote, like the system menu does
static void draw_idle_dim(void) {
    static float dim;
    bool on = s_screensaver && !test_active() && input_idle_frames() > 5 * 60 * gfx_refresh_hz();
    dim = approach(dim, on ? 1.0f : 0.0f, on ? 0.6f : 9.0f);
    if (dim < 0.01f) return;
    d2_begin();
    d2_rect(0, 0, UI_W, UI_H, rgba(0, 0, 0, (u8)(dim * 170)));
}

// more than one after a late picture; a script counts in frames, and loading has nothing to catch up
static int refreshes_passed(void) {
    u32 n = gfx_refreshes() - s_refresh;
    s_refresh += n;
    return test_active() || !s_ready ? 1 : clampi((int)n, 1, 4);
}

void app_start(const Scene* first) {
    SYS_SetPowerCallback(on_power);
    SYS_SetResetCallback(on_reset);
    WPAD_SetPowerButtonCallback(on_wpad_power);
    s_screensaver = CONF_GetScreenSaverMode() > 0;
    // game time is 60 steps a second whatever the display does
    float steps_per_refresh = 60.0f / gfx_refresh_hz(), owed = 0;
    enter(first);
    for (;;) {
        if (s_power) { shut_down(); SYS_ResetSystem(SYS_POWEROFF, 0, 0); }
        if (s_reset) app_quit();
        test_frame_begin();
        input_update();
        audio_update();
        owed += steps_per_refresh * refreshes_passed();
        for (int n = 0; owed >= 1.0f; owed -= 1.0f, n++) {
            if (n) input_clear_edges();
            step();
        }

        gfx_frame_begin();
        if (s_cur->draw) s_cur->draw();
        if (s_fade > 0) draw_switch();
        draw_idle_dim();
        gfx_frame_end();
        test_frame_end();
    }
}
