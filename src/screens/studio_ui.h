// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_STUDIO_UI_H
#define PI_STUDIO_UI_H

#include "../core/common.h"

// immediate-mode widgets for peb studio: pointer first, d-pad navigable. widgets register
// every frame; the d-pad moves the focus spatially between them

typedef struct {
    bool hover, focus, clicked, held;
    bool fired;     // the click, then repeats while the button stays down (steppers)
    float hot;      // smoothed hover/focus 0..1
    float press;    // smoothed press 0..1
} SuState;

// the remote that drives the studio, as of this drawn frame
typedef struct {
    int  chan;              // -1 with no remote connected
    u32  down, held;
    bool valid;             // pointer on screen
    float x, y, vx;
} SuPad;

void su_reset(int chan);                 // a new visit: this remote drives until another one is picked up
void su_update(void);                    // every simulation step: gathers presses for the next drawn frame
void su_drop(void);                      // forget the presses waiting to be drawn
const SuPad* su_pad(void);
bool su_pressed(u32 mask);
void su_begin(bool input_enabled);
void su_end(void);
SuState su_item(int id, float x, float y, float w, float h);
SuState su_zone(int id, float x, float y, float w, float h);   // answers the pointer only
// drag widgets: x in 0..1 across the rect while held or nudged with left/right
SuState su_slider(int id, float x, float y, float w, float h, float* value);
bool su_rect(int id, float* x, float* y, float* w, float* h);
void su_focus(int id);                   // where the d-pad's focus is, or starts from after pointing
int  su_focused(void);
bool su_by_pointer(void);

// a tile is a framed well, its art drawn between the two calls: soft ring hovered, solid ring chosen
void su_tile_begin(float* x, float* y, float* w, float* h, const SuState* s, GXColor top, GXColor bottom);
void su_tile_end(float x, float y, float w, float h, const SuState* s, bool chosen, int stars);   // stars > 0: locked, and its cost
void su_button(float x, float y, float w, float h, const SuState* s, const char* label, int style, int glyph);   // ui_button styles
void su_chip(float x, float y, float w, float h, const SuState* s, bool on, const char* label, float size);

#endif
