// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "input.h"
#include "gfx.h"
#include "hand.h"
#include "pointer.h"

Pad g_pad[MAX_PLAYERS];

static bool s_synth;
static Pad s_next[MAX_PLAYERS];
static int s_rumble[MAX_PLAYERS];
static bool s_next_shake[MAX_PLAYERS];
static bool s_rumble_on = true;
static u32 s_mute[MAX_PLAYERS];          // held buttons nobody gets to see until they are let go
static u8 s_remote[MAX_PLAYERS] = {0, 1, 2, 3};   // the remote behind each pad
static int s_idle;                 // frames since anyone touched or connected a remote

void input_init(void) {
    WPAD_Init();
    WPAD_SetDataFormat(WPAD_CHAN_ALL, WPAD_FMT_BTNS_ACC_IR);
    WPAD_SetVRes(WPAD_CHAN_ALL, g_rmode->fbWidth, g_rmode->xfbHeight);
    hand_init();
    for (int i = 0; i < MAX_PLAYERS; i++) {
        g_pad[i].px = UI_W * 0.5f;
        g_pad[i].py = UI_H * 0.5f;
        s_next[i] = g_pad[i];
    }
}

void input_mute(int c, u32 buttons) {
    s_mute[c] |= buttons;
    g_pad[c].held &= ~buttons;
    g_pad[c].down &= ~buttons;
    g_pad[c].up &= ~buttons;
}

void input_synthetic(bool on) { s_synth = on; }
bool input_is_synthetic(void) { return s_synth && !hand_on(); }
void sim_connect(int c, bool on) { s_next[c].connected = on; }
void sim_point(int c, float x, float y) { s_next[c].px = x; s_next[c].py = y; s_next[c].ptr_valid = true; }
void sim_hold(int c, u32 b) { s_next[c].held = b; }
void sim_shake(int c) { s_next_shake[c] = true; }

// uncalibrated remotes divide by zero in the library; fast-math folds isfinite, so test the bits
static float sane(float v, float fallback) {
    u32 bits;
    memcpy(&bits, &v, sizeof bits);
    return (bits & 0x7f800000u) == 0x7f800000u ? fallback : v;
}

static void finish_pad(int c, Pad* p, u32 prev_held, float prev_x, float prev_y, bool prev_valid) {
    s_mute[c] &= p->held;
    p->held &= ~s_mute[c];
    p->down = p->held & ~prev_held;
    p->up = prev_held & ~p->held;
    p->pvx = (p->ptr_valid && prev_valid) ? p->px - prev_x : 0;
    p->pvy = (p->ptr_valid && prev_valid) ? p->py - prev_y : 0;
    bool changed = p->down || p->up || fabsf(p->pvx) + fabsf(p->pvy) > 0.5f || p->shake;
    if (changed) s_idle = 0;
}

static void on_report(s32 r, const WPADData* d) {
    if (!(d->data_present & WPAD_DATA_IR)) return;   // an answer to a command carries no motion
    pointer_report(r, &d->ir, v3(sane(d->gforce.x, 0), sane(d->gforce.y, 0), sane(d->gforce.z, 1)));
}

static void scan_hands(void) {
    for (int c = 0; c < MAX_PLAYERS; c++) {
        int r = s_remote[c];
        HandWant w = {s_next[r].px, s_next[r].py, s_next[r].held, s_next_shake[r], g_pad[c].px, g_pad[c].py};
        s_next_shake[r] = false;
        hand_frame(r, &w);
        while (hand_report(r)) on_report(r, hand_data(r));
    }
}

void input_update(void) {
    s_idle++;
    if (s_synth && !hand_on()) {
        for (int c = 0; c < MAX_PLAYERS; c++) {
            Pad* p = &g_pad[c];
            u32 ph = p->held;
            float ox = p->px, oy = p->py;
            bool ov = p->ptr_valid;
            int r = s_remote[c];
            p->connected = s_next[r].connected;
            p->held = s_next[r].held;
            p->px = s_next[r].px; p->py = s_next[r].py; p->ptr_valid = s_next[r].ptr_valid;
            p->shake = s_next_shake[r];
            p->shake_power = approach(p->shake_power, p->shake ? 3.0f : 0.0f, 10.0f);
            p->gx = 0; p->gy = 0; p->gz = 1;
            s_next_shake[r] = false;
            finish_pad(c, p, ph, ox, oy, ov);
        }
        return;
    }

    if (s_synth) scan_hands();
    else WPAD_ReadPending(WPAD_CHAN_ALL, on_report);
    for (int c = 0; c < MAX_PLAYERS; c++) {
        Pad* p = &g_pad[c];
        int r = s_remote[c];
        u32 type;
        u32 ph = p->held;
        float ox = p->px, oy = p->py;
        bool ov = p->ptr_valid, was = p->connected;
        p->connected = s_synth ? s_next[r].connected : WPAD_Probe(r, &type) == WPAD_ERR_NONE;
        if (!p->connected) {
            p->held = 0; p->ptr_valid = false; p->shake = false;
            p->nunchuk = false; p->stick_x = p->stick_y = 0;
            s_rumble[c] = 0;
            if (was) WPAD_Rumble(r, 0);   // the library would resend the motor bit on reconnect
            finish_pad(c, p, ph, ox, oy, ov);
            continue;
        }
        if (!was) s_idle = 0;
        WPADData* d = s_synth ? hand_data(r) : WPAD_Data(r);
        p->held = d->btns_h;
        p->nunchuk = d->exp.type == WPAD_EXP_NUNCHUK;
        pointer_frame(r, p);
        p->gx = sane(d->gforce.x, 0); p->gy = sane(d->gforce.y, 0); p->gz = sane(d->gforce.z, 1);
        p->roll = sane(d->orient.roll, 0) * PI_F / 180.0f;
        p->pitch = sane(d->orient.pitch, 0) * PI_F / 180.0f;
        if (p->nunchuk) {
            float a = sane(d->exp.nunchuk.js.ang, 0) * PI_F / 180.0f, m = clampf(sane(d->exp.nunchuk.js.mag, 0), 0, 1);
            p->stick_x = m * sinf(a);
            p->stick_y = m * cosf(a);
        } else {
            p->stick_x = p->stick_y = 0;
        }
        float g = sqrtf(p->gx * p->gx + p->gy * p->gy + p->gz * p->gz);
        float energy = fabsf(g - 1.0f);
        p->shake_power = approach(p->shake_power, energy, 12.0f);
        finish_pad(c, p, ph, ox, oy, ov);

        if (s_rumble[c] > 0) {
            WPAD_Rumble(r, --s_rumble[c] > 0);
        }
    }
}

void input_rumble_stop(void) {
    if (s_synth) return;
    for (int c = 0; c < MAX_PLAYERS; c++)
        if (s_rumble[c] > 0) { s_rumble[c] = 0; WPAD_Rumble(s_remote[c], 0); }
}

void input_swap(int a, int b) {
    input_rumble_stop();
    Pad p = g_pad[a];
    g_pad[a] = g_pad[b];
    g_pad[b] = p;
    u8 r = s_remote[a];
    s_remote[a] = s_remote[b];
    s_remote[b] = r;
    u32 m = s_mute[a];
    s_mute[a] = s_mute[b];
    s_mute[b] = m;
}

void input_rumble_enable(bool on) {
    s_rumble_on = on;
    if (!on) input_rumble_stop();
}

// a second simulation step inside one displayed frame must not see the same button press again
void input_clear_edges(void) {
    for (int c = 0; c < MAX_PLAYERS; c++) {
        g_pad[c].down = g_pad[c].up = 0;
        g_pad[c].shake = false;
    }
}

// two frames until a picture is on the wire and a little for the tv; a scripted pad sees the game itself
float input_lag(void) { return input_is_synthetic() ? 0 : 0.05f; }

int input_idle_frames(void) { return s_idle; }

void input_rumble(int c, int frames) {
    // the library remembers a motor switched on while its remote is away, and starts it on reconnect
    if (c < 0 || c >= MAX_PLAYERS || s_synth || !s_rumble_on || !g_pad[c].connected) return;
    if (frames > s_rumble[c]) {
        if (s_rumble[c] == 0) WPAD_Rumble(s_remote[c], 1);
        s_rumble[c] = frames;
    }
}

int input_any_down(u32 mask) {
    for (int c = 0; c < MAX_PLAYERS; c++)
        if (g_pad[c].connected && (g_pad[c].down & mask)) return c;
    return -1;
}
