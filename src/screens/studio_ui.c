// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// peb studio widgets: immediate mode with a little retained state per id for hover/press
// animation and spatial d-pad navigation
#include "studio_ui.h"
#include "../core/audio.h"
#include "../core/draw2d.h"
#include "../core/input.h"
#include "../core/test.h"
#include "ui.h"

#include <stdio.h>

#define DPAD (BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT)

#define MAXW 160
typedef struct { int id; float x, y, w, h; bool slider, zone; } Wid;
static Wid s_cur[MAXW], s_prev[MAXW];
static int s_ncur, s_nprev;
static int s_focus = -1, s_drag = -1, s_rep = -1;
static float s_rep_t;
static bool s_input, s_ptr_mode;
static SuPad s_pad = {-1};
static int s_chan = -1;
static u32 s_down;

typedef struct { int id; float hot, press; u32 seen; } Anim;
static Anim s_anim[MAXW];
static u32 s_tick;

static Anim* anim_of(int id) {
    Anim* free_slot = NULL;
    for (int i = 0; i < MAXW; i++) {
        if (s_anim[i].id == id && s_anim[i].seen) return &s_anim[i];
        if (!free_slot && (s_anim[i].seen + 120 < s_tick || !s_anim[i].seen)) free_slot = &s_anim[i];
    }
    if (!free_slot) free_slot = &s_anim[s_tick % MAXW];
    memset(free_slot, 0, sizeof *free_slot);
    free_slot->id = id;
    return free_slot;
}

bool su_rect(int id, float* x, float* y, float* w, float* h) {
    for (int i = 0; i < s_nprev; i++) {
        const Wid* r = &s_prev[i];
        if (r->id != id) continue;
        *x = r->x; *y = r->y; *w = r->w; *h = r->h;
        return true;
    }
    return false;
}

void su_focus(int id) { s_focus = id; }
int su_focused(void) { return s_focus; }
bool su_by_pointer(void) { return s_ptr_mode; }
const SuPad* su_pad(void) { return &s_pad; }
bool su_pressed(u32 mask) { return s_input && (s_pad.down & mask); }

void su_drop(void) {
    s_down = 0;
    s_drag = s_rep = -1;
}

void su_reset(int chan) {
    s_chan = chan;
    su_drop();
}

// drawing reads the input, and at 50 hz two steps can share one drawn frame: presses wait here for it
void su_update(void) {
    ui_input_tick();
    if (s_chan < 0 || !g_pad[s_chan].connected) {
        s_chan = -1;
        s_down = 0;
        for (int c = 0; c < MAX_PLAYERS && s_chan < 0; c++) if (g_pad[c].connected) s_chan = c;
    }
    for (int c = 0; c < MAX_PLAYERS; c++)
        if (c != s_chan && g_pad[c].connected && g_pad[c].down) { su_reset(c); return; }
    if (s_chan >= 0) s_down |= g_pad[s_chan].down;
}

void su_begin(bool input_enabled) {
    s_tick++;
    s_input = input_enabled;
    memset(&s_pad, 0, sizeof s_pad);
    s_pad.chan = s_chan;
    if (s_chan >= 0) {
        const Pad* p = &g_pad[s_chan];
        s_pad = (SuPad){s_chan, s_down, p->held, p->ptr_valid, p->px, p->py, p->pvx};
    }
    s_down = 0;
    s_ptr_mode = ui_pointing();
    s_ncur = 0;
    if (!(s_pad.held & BTN_A)) s_drag = s_rep = -1;
}

static bool inside(float x, float y, float w, float h) {
    return s_pad.valid && s_pad.x >= x && s_pad.x < x + w && s_pad.y >= y && s_pad.y < y + h;
}

static SuState widget(int id, float x, float y, float w, float h, bool zone) {
    SuState st;
    memset(&st, 0, sizeof st);
    if (s_ncur < MAXW) s_cur[s_ncur++] = (Wid){id, x, y, w, h, false, zone};
    bool in = inside(x, y, w, h);
    st.hover = s_input && s_ptr_mode && in;
    if (st.hover && s_focus != id && !zone) {
        s_focus = id;
        sfx_play(SFX_UI_MOVE, 0.35f, 1.0f, 0);
    }
    st.focus = !zone && s_focus == id;
    // the pointer clicks what is under it, the d-pad clicks what has the focus
    bool target = s_ptr_mode ? in : st.focus;
    st.clicked = s_input && (s_pad.down & BTN_A) && target;
    st.held = s_input && (s_pad.held & BTN_A) && (target || s_drag == id);
    if (st.clicked) { s_rep = id; s_rep_t = 0; st.fired = true; }
    else if (st.held && s_rep == id && target) {
        s_rep_t += 1.0f / gfx_refresh_hz();
        if (s_rep_t > 0.4f) { s_rep_t -= 0.08f; st.fired = true; }
    }
    Anim* a = anim_of(id);
    a->seen = s_tick;
    a->hot = approach(a->hot, (s_ptr_mode ? st.hover : st.focus) ? 1.0f : 0.0f, 16.0f);
    a->press = approach(a->press, st.held ? 1.0f : 0.0f, 24.0f);
    if (st.clicked) a->press = 1;
    st.hot = a->hot;
    st.press = a->press;
    return st;
}

SuState su_item(int id, float x, float y, float w, float h) { return widget(id, x, y, w, h, false); }
SuState su_zone(int id, float x, float y, float w, float h) { return widget(id, x, y, w, h, true); }

SuState su_slider(int id, float x, float y, float w, float h, float* value) {
    SuState st = su_item(id, x, y, w, h);
    s_cur[s_ncur - 1].slider = true;
    if (st.clicked && s_ptr_mode) s_drag = id;
    if (s_drag == id && s_pad.valid) *value = saturate((s_pad.x - x) / w);
    if (st.focus && s_input && !s_ptr_mode) {
        if (s_pad.held & BTN_LEFT) *value = saturate(*value - 0.012f);
        if (s_pad.held & BTN_RIGHT) *value = saturate(*value + 0.012f);
    }
    return st;
}

static void dpad(void) {
    const Wid* f = NULL;
    int first = -1;
    for (int i = 0; i < s_ncur; i++) {
        if (s_cur[i].zone) continue;
        if (first < 0) first = i;
        if (s_cur[i].id == s_focus) f = &s_cur[i];
    }
    if (first < 0) return;
    if (!f) { s_focus = s_cur[first].id; return; }
    // sliders keep left/right for themselves
    if (f->slider && (s_pad.down & (BTN_LEFT | BTN_RIGHT))) return;
    float dx = (s_pad.down & BTN_RIGHT) ? 1 : (s_pad.down & BTN_LEFT) ? -1 : 0;
    float dy = dx != 0 ? 0 : (s_pad.down & BTN_DOWN) ? 1 : -1;
    float best = 1e9f;
    int pick = -1;
    for (int i = 0; i < s_ncur; i++) {
        const Wid* c = &s_cur[i];
        if (c->id == f->id || c->zone) continue;
        // edge to edge along the way, only the gap across it: the next in a row or column always wins
        float along = dx > 0 ? c->x - (f->x + f->w) : dx < 0 ? f->x - (c->x + c->w) : dy > 0 ? c->y - (f->y + f->h) : f->y - (c->y + c->h);
        if (along < -4) continue;
        float across = dx != 0 ? maxf(0, maxf(c->y - (f->y + f->h), f->y - (c->y + c->h))) : maxf(0, maxf(c->x - (f->x + f->w), f->x - (c->x + c->w)));
        float off = dx != 0 ? fabsf(c->y + c->h * 0.5f - f->y - f->h * 0.5f) : fabsf(c->x + c->w * 0.5f - f->x - f->w * 0.5f);
        float score = along + across * 3 + off * 0.3f;
        if (score < best) { best = score; pick = c->id; }
    }
    if (pick >= 0) { s_focus = pick; sfx_play(SFX_UI_MOVE, 0.4f, 1.05f, 0); }
    else sfx_play(SFX_UI_ERROR, 0.2f, 1.3f, 0);
}

void su_end(void) {
    if (s_input && (s_pad.down & DPAD)) dpad();
    memcpy(s_prev, s_cur, sizeof(Wid) * s_ncur);
    s_nprev = s_ncur;
}

// ------------------------------------------------------------------ drawing

void su_tile_begin(float* x, float* y, float* w, float* h, const SuState* s, GXColor top, GXColor bottom) {
    float g = s->hot * 1.5f - s->press * 2.0f;
    *x -= g; *y -= g; *w += g * 2; *h += g * 2;
    d2_shadow(*x, *y + 2, *w, *h, 5, 7, rgba(0, 16, 40, 44));
    d2_rrect_grad(*x, *y, *w, *h, 5, top, bottom);
}

void su_tile_end(float x, float y, float w, float h, const SuState* s, bool chosen, int stars) {
    ui_outline(x, y, w, h, 5, 1, rgba(12, 22, 40, 46));
    if (chosen) ui_outline(x - 1.5f, y - 1.5f, w + 3, h + 3, 6, 3, UI_ACCENT);
    if (s->hot > 0.02f) ui_focus_ring(x, y, w, h, 5, s->hot);
    if (chosen) {
        float r = clampf(minf(w, h) * 0.17f, 7, 10);
        d2_circle(x + w - r + 1, y + r - 1, r + 1.5f, WHITE);
        d2_circle(x + w - r + 1, y + r - 1, r, UI_ACCENT);
        ui_check(x + w - r + 1, y + r - 1, r * 1.5f, WHITE);
    }
    if (stars > 0) {
        // what it takes, on a plate along the bottom edge
        char n[12];
        snprintf(n, sizeof n, "%d", stars);
        float sz = clampf(h * 0.3f, 13, 18), tw = ui_display_width(n, sz), pw = tw + sz * 1.9f, ph = sz + 5;
        float px = x + (w - pw) * 0.5f, py = y + h - ph - 3;
        d2_rrect(px, py, pw, ph, 3, rgba(8, 13, 24, 225));
        d2_star(px + sz * 0.75f, py + ph * 0.5f, sz * 0.42f, 0, UI_GOLD);
        ui_display(n, px + sz * 1.4f, py + ph * 0.5f, sz, ALIGN_LEFT, WHITE, NO_OUTLINE);
    }
}

// the front end's angled buttons, driven by a widget
void su_button(float x, float y, float w, float h, const SuState* s, const char* label, int style, int glyph) {
    UiBtn b;
    memset(&b, 0, sizeof b);
    ui_btn(&b, NULL, x, y + s->press * 1.5f, w - h * 0.24f, h, -10);
    b.hover = s->hot;
    b.press_t = -1;
    b.enabled = true;
    ui_button(&b, label, style, glyph, s->hot > 0.02f);
}

void su_chip(float x, float y, float w, float h, const SuState* s, bool on, const char* label, float size) {
    float sk = h * 0.24f;
    w -= sk;
    y += s->press * 1.5f;
    ui_slab(x, y, w, h, sk, 1, on ? UI_ACCENT_DK : UI_BORDER);
    ui_slab_focus(x, y, w, h, sk, s->hot);
    if (on) d2_skew_rect_grad(x, y, w, h, sk, UI_ACCENT_LT, UI_ACCENT_DK);
    else d2_skew_rect_grad(x, y, w, h, sk, WHITE, rgb(236, 239, 244));
    ui_display(label, x + (w + sk) * 0.5f, y + h * 0.5f, size, ALIGN_CENTER, on ? WHITE : UI_INK, NO_OUTLINE);
}
