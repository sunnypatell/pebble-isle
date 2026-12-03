// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_STUDIO_UI_H
#define PI_STUDIO_UI_H

#include "../core/common.h"

// immediate-mode widgets for peb studio: pointer first, d-pad navigable. widgets register
// every frame; d-pad moves focus spatially between last frame's widgets

typedef struct {
    bool hover, focus, clicked, held;
    float hot;      // smoothed hover/focus 0..1
    float press;    // smoothed press 0..1
} SuState;

void su_begin(bool input_enabled);
void su_end(void);
SuState su_item(int id, float x, float y, float w, float h);
// drag widgets: x in 0..1 across the rect while held or nudged with left/right
SuState su_slider(int id, float x, float y, float w, float h, float* value);
bool su_find(int id, float* cx, float* cy);
bool su_rect(int id, float* x, float* y, float* w, float* h);
// while blocked, widgets draw but neither react nor join navigation (under a dialog)
void su_block(bool on);
void su_focus(int id);
int  su_focused(void);
bool su_pointer_active(void);

// look
#define SU_INK    rgb(44, 50, 62)
#define SU_SUB    rgb(112, 120, 136)
#define SU_RULE   rgb(218, 223, 230)
#define SU_PANEL  rgb(250, 251, 252)
#define SU_ACCENT rgb(41, 182, 236)
void su_panel(float x, float y, float w, float h);
void su_card(float x, float y, float w, float h, const SuState* s, bool selected);
void su_button(float x, float y, float w, float h, const SuState* s, const char* label, int style);   // 0 plain, 1 primary, 2 quiet
void su_lock_badge(float cx, float cy, float s);
void su_star_cost(float x, float y, int stars, float size, GXColor c);

#endif
