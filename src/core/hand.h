// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_HAND_H
#define PI_HAND_H

#include "input.h"

// hand=steady|typical|shaky: a bot's wishes become the camera dots and accelerometer counts of a person holding
// the remote, read by the same code as a real one. without the key a scripted pointer stays perfect
typedef struct {
    float x, y;        // where the bot wants the pointer, ui px
    u32   held;
    bool  shake;       // a shake starts this frame
    float seen_x, seen_y;   // where the pointer is on the screen now
} HandWant;

void hand_init(void);
bool hand_on(void);
void hand_frame(int chan, const HandWant* w);          // once per displayed frame, before its reports
bool hand_report(int chan);                            // the frame's next report, false when it has had them all
WPADData* hand_data(int chan);

#endif
