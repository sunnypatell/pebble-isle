// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_INPUT_H
#define PI_INPUT_H

#include "common.h"
#include <wiiuse/wpad.h>

// buttons are the wpad bits. dolphin's default keyboard/mouse mapping: pointer =
// mouse, A = left click, B = right click, shake = middle click, 1/2 = keys 1/2,
// +/- = E/Q, home = enter, d-pad = arrow keys
#define BTN_A     WPAD_BUTTON_A
#define BTN_B     WPAD_BUTTON_B
#define BTN_1     WPAD_BUTTON_1
#define BTN_2     WPAD_BUTTON_2
#define BTN_PLUS  WPAD_BUTTON_PLUS
#define BTN_MINUS WPAD_BUTTON_MINUS
#define BTN_HOME  WPAD_BUTTON_HOME
#define BTN_UP    WPAD_BUTTON_UP
#define BTN_DOWN  WPAD_BUTTON_DOWN
#define BTN_LEFT  WPAD_BUTTON_LEFT
#define BTN_RIGHT WPAD_BUTTON_RIGHT
#define BTN_DPAD  (BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT)
#define BTN_Z     WPAD_NUNCHUK_BUTTON_Z
#define BTN_C     WPAD_NUNCHUK_BUTTON_C

typedef struct {
    bool  connected, nunchuk;
    u32   held, down, up;          // down/up are edges this frame
    bool  ptr_valid;               // pointer is on screen
    float px, py;                  // pointer in ui coords (last valid position is kept)
    float pvx, pvy;                // pointer velocity, ui px per frame
    float gx, gy, gz;              // acceleration in g
    float roll, pitch;             // radians, remote held pointing at the screen
    float stick_x, stick_y;        // nunchuk stick -1..1, y up
    bool  shake;                   // shake gesture started this frame
    float shake_power;             // smoothed motion energy, ~0 at rest
} Pad;

extern Pad g_pad[MAX_PLAYERS];

void input_init(void);
void input_update(void);
void input_rumble(int chan, int frames);
void input_rumble_enable(bool on);   // the options toggle; off also stops any rumble in progress
void input_rumble_stop(void);        // engine: before anything that stalls the frame loop
void input_swap(int a, int b);       // the remotes behind two pads trade places, for one that steps in for another
void input_mute(int chan, u32 buttons);   // engine: these stay unseen until they have been let go
void input_clear_edges(void);        // engine: between two simulation steps of one frame
float input_lag(void);               // seconds the picture a player presses at lies behind the game
int  input_idle_frames(void);        // frames since anyone did anything; keeps counting while remotes sleep
// first channel that pressed any of mask this frame, or -1
int  input_any_down(u32 mask);

// synthetic input for autotest bots: real remotes are ignored and these calls
// define what the pads report on the next input_update
void input_synthetic(bool on);
bool input_is_synthetic(void);
void sim_connect(int chan, bool on);
void sim_point(int chan, float x, float y);          // pointer position (valid)
void sim_hold(int chan, u32 buttons);                // held set for next frame
void sim_shake(int chan);

#endif
