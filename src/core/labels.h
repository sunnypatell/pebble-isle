// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_LABELS_H
#define PI_LABELS_H

#include "common.h"

// world-anchored ui labels (name tags, "P1" markers, short callouts) that never overlap.
// each frame: labels_begin(), labels_add() for every label, then labels_draw() during 2d.
// colliding labels stack upward with a thin leader line back to their anchor; offsets are
// smoothed per id so tags don't jitter or swap places when characters cross.

void labels_begin(void);
// a hud panel reports itself as it draws: labels between x0 and x1 then step aside instead of stacking above y
void labels_roof(float x0, float x1, float y);
// id: stable per label (player slot, or 100+ for other things). (ax, ay) is the anchor in ui
// coords, usually gfx_project() of a point just above the head. higher priority keeps its spot
void labels_add(int id, float ax, float ay, const char* text, GXColor bg, GXColor fg, int priority, float alpha);
void labels_draw(void);

#endif
