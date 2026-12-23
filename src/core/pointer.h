// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_POINTER_H
#define PI_POINTER_H

#include "input.h"

// a pointer that is easy to hold still, and shakes that count when they are meant

void pointer_report(int remote, const struct ir_t* ir, V3 g);          // every report, in order
void pointer_frame(int remote, Pad* p);                                // once a frame: ptr_valid, px, py and shake

#endif
