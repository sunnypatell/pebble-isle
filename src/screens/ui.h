// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_UI_H
#define PI_UI_H

// shared front-end kit in a crisp sports-broadcast style: light panels with small radii,
// angled bars, condensed italic display type, one cyan accent and strong contrast.
// buttons have hover/press feel; d-pad + pointer navigation; confirm dialogs; backdrop.

#include "../core/app.h"
#include "../core/audio.h"
#include "../core/crowd.h"
#include "../core/draw2d.h"
#include "../core/fx.h"
#include "../core/game.h"
#include "../core/hud.h"
#include "../core/input.h"
#include "../core/labels.h"
#include "../core/pebs.h"
#include "../core/save.h"
#include "../core/test.h"
#include "../core/world.h"

// ---- palette ----
#define UI_INK        rgb(26, 32, 44)
#define UI_INK_SOFT   rgb(106, 114, 128)
#define UI_INK_FAINT  rgb(174, 180, 190)
#define UI_PANEL_TOP  rgb(255, 255, 255)
#define UI_PANEL_BOT  rgb(242, 244, 247)
#define UI_FILL       rgb(234, 237, 241)
#define UI_LINE       rgb(225, 229, 234)
#define UI_BORDER     rgb(206, 211, 218)
#define UI_DARK       rgb(20, 27, 40)
#define UI_DARK2      rgb(36, 46, 64)
#define UI_ACCENT     rgb(41, 182, 236)
#define UI_ACCENT_LT  rgb(96, 206, 247)
#define UI_ACCENT_DK  rgb(12, 128, 188)
#define UI_GOLD       rgb(246, 186, 40)
#define UI_GOLD_DARK  rgb(196, 132, 12)
#define UI_RED        rgb(228, 70, 70)
#define UI_SHADOW     rgba(0, 16, 40, 56)
#define UI_R          6.0f
// inside the title-safe area (gfx.h): side margin, top of the content, lowest y, the button row on it
#define UI_MX         (UI_SAFE_X + 4.0f)
#define UI_TOP        84.0f
#define UI_BOTTOM     (UI_H - UI_SAFE_Y)
#define UI_BTN_H      46.0f

static inline GXColor ui_lighten(GXColor c, float t) { return color_lerp(c, rgba(255, 255, 255, c.a), t); }
static inline GXColor ui_darken(GXColor c, float t) { return color_lerp(c, rgba(14, 18, 28, c.a), t); }
static inline GXColor ui_fade(GXColor c, float a) { c.a = (u8)(c.a * saturate(a)); return c; }
// up between a and b, down between c and d
static inline float window(float x, float a, float b, float c, float d) { return smoothstep(a, b, x) * (1 - smoothstep(c, d, x)); }

// ---- buttons ----
typedef struct {
    const char* id;          // autotest target name
    float x, y, w, h;        // resting layout rect
    float delay;             // appear delay after scene entry, seconds
    float hover;             // smoothed 0..1
    float hide;              // 0 shown .. 1 gone: a panel easing out takes its buttons with it
    float press_t;           // app_time() of the last click (<0 never)
    bool  enabled;
    bool  confirm;           // decisive action: plays the confirm cue instead of select
    bool  dpad_only;         // the pointer passes through it: an area whose parts have their own targets
} UiBtn;

typedef struct { float cx, cy, sx, sy, a, slide; } UiXf;

void  ui_btn(UiBtn* b, const char* id, float x, float y, float w, float h, float delay);
UiXf  ui_btn_xf(const UiBtn* b);              // slide-in, hover grow, press dip
float ui_appear(float delay);                  // 0..1 visibility from scene time
bool  ui_btn_contains(const UiBtn* b, float px, float py);

typedef struct {
    UiBtn* b;
    int    n;
    int    focus;            // focused index or -1
    int    pad;              // -1 = any connected remote, else only this channel
    int    dpad_pad;         // -1 = any remote moves the focus with its d-pad, else only this channel; MAX_PLAYERS = none
    u32    ignore;           // d-pad bits the caller consumed this frame
    u32    mute;             // bit per channel: presses the caller already used this frame
    bool   dpad;             // last input came from the d-pad
    bool   silent;           // no hover sounds
    bool   quiet_click;      // the caller plays its own sound for a click
    int    clicked_pad;      // pad that produced the last click
    bool   clicked_aim;      // that click came from its pointer, not from the d-pad's highlight
    int    last;             // where the d-pad picks up again after the pointer moved off
    int    fallback;         // clicked by an A that points at nothing: a screen's one way on, else -1
} UiNav;

// shared by every screen, so A never acts on a d-pad highlight while someone points somewhere else
bool ui_pointing(void);
bool ui_aims(int c);                   // the same for one remote
void ui_input_tick(void);              // once per frame, from ui_frame_begin

void ui_nav_init(UiNav* nav, UiBtn* b, int n, int focus, int pad);
// once per update: hover, d-pad moves, A clicks. returns the clicked index or -1
int  ui_nav(UiNav* nav);

enum { UI_PRIMARY, UI_SECONDARY, UI_DANGER, UI_DARK_BTN };
// angled broadcast button with an optional leading glyph (BTN_GLYPH_* or -1)
void ui_button(const UiBtn* b, const char* label, int style, int glyph, bool focused);
void ui_focus_ring(float x, float y, float w, float h, float r, float a);
// the small square controls of every stepper, carousel and pager. light plates are for dark ground
enum { UI_MINUS, UI_PLUS, UI_PREV, UI_NEXT };
void ui_plate(float x, float y, float w, float h, int icon, bool light, bool enabled, float hot, float a);
void ui_outline(float x, float y, float w, float h, float r, float t, GXColor c);
// soft drop shadow that follows an angled shape
void ui_skew_shadow(float x, float y, float w, float h, float sk, float a);
// an angled box grown by g px on every side with its slant kept: rims, borders, focus
void ui_slab(float x, float y, float w, float h, float sk, float g, GXColor c);
void ui_slab_focus(float x, float y, float w, float h, float sk, float a);

// ---- panels & text ----
void  ui_panel(float x, float y, float w, float h, float r, float a);
void  ui_header(const char* title, const char* sub);   // angled title bar, top left
void  ui_tag(const char* title, float x, float y, float a);   // a panel's heading on a dark plate, over its left edge
void  ui_footer(const char* hints);                    // dark hint bar, bottom right
// display face (condensed bold italic), uppercased; restores the ui face after
void  ui_display(const char* s, float x, float y, float size, int align, GXColor fill, GXColor outline);
float ui_display_width(const char* s, float size);
void  ui_caps(const char* s, float x, float y, float size, int align, GXColor fill);   // small tracked caps
float ui_caps_width(const char* s, float size);
float ui_wrap(const char* s, float x, float y, float size, float max_w, float line_h, int align,
              GXColor fill, GXColor outline);
// same, but never more than max_lines; the last line ends in an ellipsis when cut
float ui_wrap_n(const char* s, float x, float y, float size, float max_w, float line_h, int align,
                GXColor fill, int max_lines);
int   ui_wrap_count(const char* s, float size, float max_w);   // lines ui_wrap would draw
// as many leading sentences as fit into so many lines; s itself when all of them do
const char* ui_sentences(const char* s, float size, float max_w, int lines);
float ui_fit(const char* s, float size, float max_w);
float ui_display_fit(const char* s, float size, float max_w);
// the largest size that fits a whole row or column of labels, so they all match. NULLs are skipped
float ui_row_fit(const char* const* s, int n, float size, float max_w);
float ui_row_display_fit(const char* const* s, int n, float size, float max_w);
void  ui_fmt_record(char* out, int n, const GameDef* g, int score);
const char* ui_record_name(const GameDef* g);

// ---- little drawings ----
void ui_check(float cx, float cy, float s, GXColor c);
void ui_chevron(float cx, float cy, float s, int dir, float thick, GXColor c);   // dir -1 left, 1 right
void ui_trophy(float cx, float cy, float s, float a);
void ui_gear(float cx, float cy, float r, float ang, GXColor c, GXColor hole);
void ui_dice(float cx, float cy, float s, float ang, float a);
void ui_wordmark(float cx, float cy, float size, float appear, bool on_photo);
void ui_pointers(int only_pad);       // pointers plus the shared remote overlays
void ui_remote_overlays(void);        // no remote connected, or the lead's pointer is off screen
void ui_frame_begin(void);            // call first in every front-end draw: safe-area bookkeeping
// the remote that drives shared menus (flow.c); handed to another remote when it drops
int  flow_lead_pad(void);
void flow_set_lead_pad(int pad);
void ui_pointer_slot(int pad, int slot);
void ui_spare_pointers(void);        // fainter, for connected remotes that hold no seat in the match
// round portrait framed by a ring (color alpha 0 = neutral ring)
void ui_avatar(const Peb* p, PebFace face, float cx, float cy, float r, GXColor ring, float a);

// ---- confirm dialog ----
typedef struct {
    bool  open;
    float t0, t1;            // when it opened and closed
    const char *title, *body, *yes, *no;
    const char *alt;         // a third choice between them, NULL for none; set it after opening
    bool  danger;
    UiBtn btn[3];
    UiNav nav;
} UiConfirm;

void ui_confirm_open(UiConfirm* c, const char* title, const char* body, const char* yes, const char* no, bool danger);
// -1 while open (or closed), 0 = no / back, 1 = yes, 2 = alt
int  ui_confirm_update(UiConfirm* c);
void ui_confirm_draw(UiConfirm* c);

// ---- backdrop: the island behind the menus, with the sample cast hanging out ----
void ui_backdrop(float shade);

// ---- misc ----
void ui_music(MusicId id);            // music_play only when the track changes
void ui_ambience(AmbienceId id);     // ambience bed, switched only when it changes
void ui_whoosh(void);                 // panel / screen arrival cue
// switch the island's time of day only when it changes, baking it all at once: scenes call
// this on enter, under the black of the fade, so no later frame pays for a spread-out rebake
void ui_set_time(TimeOfDay t);
bool ui_back_pressed(int pad);        // B or HOME on the given pad (-1 any)
void ui_target(const char* id, float x, float y, float w, float h);
bool ui_target_find(const char* id, float* x, float* y, float* w, float* h);

#endif
