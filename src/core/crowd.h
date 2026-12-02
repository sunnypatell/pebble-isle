// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_CROWD_H
#define PI_CROWD_H

#include "pebs.h"

// crowd-scale peb rendering: dozens of pebs on screen at 60 fps on real hardware.
// lod 0 = full detail (close-ups), 1 = medium (mid crowd), 2 = far (tiny in frame).
void peb_draw_lod(const Peb* p, const PebPose* pose, Mtx world, int lod);
// picks a lod from the peb's distance to the current camera and its size on screen
int  peb_lod_for(V3 pos);

// the built-in sample cast: hand-designed, named pebs with distinct looks.
// used for cpu opponents, crowds and title/menu scenery.
int        peb_sample_count(void);
const Peb* peb_sample(int i);

#endif
