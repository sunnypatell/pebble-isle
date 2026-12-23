// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_DRAW2D_H
#define PI_DRAW2D_H

#include "gfx.h"

// all coordinates in ui space (UI_W x UI_H, origin top-left). edges are
// antialiased with a feathered fringe, so shapes look clean at 480p.

void d2_begin(void);   // switch to 2d (ortho, no depth, alpha blend). cheap, call freely

void d2_rect(float x, float y, float w, float h, GXColor c);
void d2_rect_grad(float x, float y, float w, float h, GXColor top, GXColor bottom);
void d2_rrect(float x, float y, float w, float h, float r, GXColor c);
void d2_rrect_grad(float x, float y, float w, float h, float r, GXColor top, GXColor bottom);
void d2_rrect_outline(float x, float y, float w, float h, float r, float thick, GXColor c);
void d2_shadow(float x, float y, float w, float h, float r, float blur, GXColor c);   // soft drop shadow
void d2_skew_shadow(float x, float y, float w, float h, float skew, float r, float blur, GXColor c);   // the same for d2_skew_rect
void d2_circle(float cx, float cy, float r, GXColor c);
void d2_circle_grad(float cx, float cy, float r, GXColor inner, GXColor outer);
// a disc at (cx, cy) whose gradient peaks at (hx, hy), which must lie inside it
void d2_circle_grad_at(float cx, float cy, float r, float hx, float hy, GXColor inner, GXColor outer);
// arc band from angle a0 to a1 (radians, 0 = up, clockwise)
void d2_ring(float cx, float cy, float r, float thick, float a0, float a1, GXColor c);
void d2_line(float x0, float y0, float x1, float y1, float w, GXColor c);
void d2_rrect_rot(float cx, float cy, float w, float h, float r, float angle, GXColor c);   // rounded box turned about its center
void d2_tri(float x0, float y0, float x1, float y1, float x2, float y2, GXColor c);
void d2_poly(const float* xy, int n, GXColor c);   // convex, any winding
void d2_star(float cx, float cy, float r, float angle, GXColor c);
// parallelogram with its top edge shifted right by skew: sporty broadcast-style bars
void d2_skew_rect(float x, float y, float w, float h, float skew, GXColor c);
void d2_skew_rect_grad(float x, float y, float w, float h, float skew, GXColor top, GXColor bottom);

void d2_image(const Texture* t, float x, float y, float w, float h, GXColor tint);
void d2_image_uv(const Texture* t, float x, float y, float w, float h,
                 float u0, float v0, float u1, float v1, GXColor tint);
void d2_image_rot(const Texture* t, float cx, float cy, float w, float h, float angle, GXColor tint);

// ---- text ----
// two faces: FONT_UI (barlow semibold) for menus, body and labels; FONT_DISPLAY (barlow
// condensed bold italic) for scores, timers, banners and big numbers. text_font() picks the
// face for following calls; set it back to FONT_UI when you're done
enum { ALIGN_LEFT = 0, ALIGN_CENTER = 1, ALIGN_RIGHT = 2 };
typedef enum { FONT_UI, FONT_DISPLAY, FONT_COUNT } FontId;
void  text_init(void);           // unpacks the glyph atlases: once, before the first text
void  text_font(FontId f);
#define NO_OUTLINE rgba(0, 0, 0, 0)
// y is the vertical middle of capital letters, so centering in a box is just y = box_mid.
// size is the em size in ui px. outline alpha 0 skips the outline pass
void  text_draw(const char* s, float x, float y, float size, int align, GXColor fill, GXColor outline);
void  text_drawf(float x, float y, float size, int align, GXColor fill, GXColor outline, const char* fmt, ...)
      __attribute__((format(printf, 7, 8)));
// soft dark shadow under outlined text for titles
void  text_draw_shadowed(const char* s, float x, float y, float size, int align, GXColor fill, GXColor outline);
// text lying in the 3d scene, depth tested: model takes x right, y up, z out of the page, size is in
// model units. draw it after what it lies on and before the first d2_begin
void  text_in_world(const char* s, Mtx model, float size, int align, GXColor c);
float text_width(const char* s, float size);
float text_fit(const char* s, float size, float room);   // the size at which s is no wider than room
float text_cap_height(float size);

// ---- controller glyphs and pointers ----
enum { BTN_GLYPH_A, BTN_GLYPH_B, BTN_GLYPH_1, BTN_GLYPH_2, BTN_GLYPH_PLUS, BTN_GLYPH_MINUS,
       BTN_GLYPH_HOME, BTN_GLYPH_DPAD, BTN_GLYPH_POINTER, BTN_GLYPH_SHAKE, BTN_GLYPH_TILT };
void d2_button_glyph(int glyph, float cx, float cy, float size);
// same, with strokes that stay readable on dark backgrounds
void d2_button_glyph_ex(int glyph, float cx, float cy, float size, bool on_dark);
float d2_glyph_alpha(float a);   // opacity for the button glyphs drawn next; returns the previous value
// player pointer: a chunky hand-drawn style arrow in the player's color. press 0..1 squashes it
void d2_pointer(float x, float y, int player, float press, float alpha);
// text drawn while this is on is not reported as outside the title-safe area (slide-in banners)
bool d2_safe_exempt(bool on);   // returns the previous setting, for nesting

#endif
