// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_HUD_H
#define PI_HUD_H

#include "game.h"

// shared match hud so every minigame looks and sounds consistent. all 2d: call
// after d2_begin(). functions keep tiny internal state for their sound cues.

void fmt_int(char* out, int n, int v);           // 12,345

// "3, 2, 1, GO!" for t = seconds since the countdown started. plays its beeps.
// returns true once play may begin (t >= 3)
void hud_reset(void);                   // a new match: forget the last countdown and clock
bool hud_countdown(float t);
// clock pill at the top center; pulses red and ticks in the last seconds, stands still while the time does
void hud_timer(float seconds_left);
void hud_timer_aside(float seconds_left);   // the last five seconds count beside the clock, off the callouts
// the chips' band: keep characters and callouts above HUD_CHIPS_TOP so the chips never hide them
#define HUD_CHIPS_H 50.0f
#define HUD_CHIPS_TOP (UI_H - UI_SAFE_Y - 6.0f - HUD_CHIPS_H)
// player chips along the bottom: color, name, label (e.g. "42%"). lead_mask bit i = crown
void hud_scores(const MatchSetup* s, const char* const labels[MAX_PLAYERS], int lead_mask);
// big center banner ("FINISH!", "ROUND 2"); t = seconds since shown. false once gone (~2 s)
bool hud_banner(const char* text, float t, GXColor color);
// floating text that rises and fades over ~1 s (score popups); age = seconds since spawn
void hud_popup(float x, float y, const char* text, GXColor color, float age);
// controls hint line with glyph tokens like "[A] Throw" at the bottom center
void hud_hint(const char* line, float alpha);
void hud_hint_at(const char* line, float alpha, float y);   // the same with its top edge at y

// ---- appended by the front end ----
// a line with inline controller glyph tokens ("[A] Throw  [B] Jump"), y = text middle
void  hud_glyph_text(const char* line, float x, float y, float size, int align, GXColor fill, GXColor outline);
float hud_glyph_text_width(const char* line, float size);
// display-font text whose digits sit in fixed cells, for anything that counts
void  hud_digits(const char* s, float x, float y, float size, int align, GXColor fill);

#endif
