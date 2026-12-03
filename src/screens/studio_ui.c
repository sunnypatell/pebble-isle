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

#define MAXW 160
typedef struct { int id; float x, y, w, h; bool slider; } Wid;
static Wid s_cur[MAXW], s_prev[MAXW];
static int s_ncur, s_nprev;
static int s_focus = -1, s_drag = -1;
static bool s_input, s_ptr_mode, s_block;
static float s_last_px = -1, s_last_py = -1;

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

static const Wid* find_prev(int id) {
    for (int i = 0; i < s_nprev; i++) if (s_prev[i].id == id) return &s_prev[i];
    return NULL;
}

bool su_find(int id, float* cx, float* cy) {
    const Wid* w = find_prev(id);
    if (!w) return false;
    *cx = w->x + w->w * 0.5f;
    *cy = w->y + w->h * 0.5f;
    return true;
}

void su_debug_dump(void) {
    char buf[400];
    int n = 0;
    for (int i = 0; i < s_nprev && n < 380; i++) n += snprintf(buf + n, sizeof buf - n, "%d ", s_prev[i].id);
    buf[n] = 0;
    test_log("ui: %d widgets: %s (cur %d, block %d)", s_nprev, buf, s_ncur, s_block);
}

void su_focus(int id) { s_focus = id; }
int su_focused(void) { return s_focus; }
bool su_pointer_active(void) { return s_ptr_mode; }

void su_begin(bool input_enabled) {
    s_tick++;
    s_input = input_enabled;
    const Pad* p = &g_pad[0];
    if (p->ptr_valid && (fabsf(p->px - s_last_px) + fabsf(p->py - s_last_py) > 1.5f)) s_ptr_mode = true;
    if (p->down & (BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT)) s_ptr_mode = false;
    s_last_px = p->px; s_last_py = p->py;
    s_ncur = 0;
    if (!(p->held & BTN_A)) s_drag = -1;
}

static bool inside(const Pad* p, float x, float y, float w, float h) {
    return p->ptr_valid && p->px >= x && p->px < x + w && p->py >= y && p->py < y + h;
}

void su_block(bool on) { s_block = on; }

bool su_rect(int id, float* x, float* y, float* w, float* h) {
    const Wid* r = find_prev(id);
    if (!r) return false;
    *x = r->x; *y = r->y; *w = r->w; *h = r->h;
    return true;
}

SuState su_item(int id, float x, float y, float w, float h) {
    SuState st;
    memset(&st, 0, sizeof st);
    if (s_block) return st;
    if (s_ncur < MAXW) s_cur[s_ncur++] = (Wid){id, x, y, w, h, false};
    const Pad* p = &g_pad[0];
    st.hover = s_input && s_ptr_mode && inside(p, x, y, w, h);
    if (st.hover && s_focus != id) {
        s_focus = id;
        sfx_play(SFX_UI_MOVE, 0.35f, 1.0f, 0);
    }
    st.focus = s_focus == id;
    // pointer mode clicks what's under the pointer; d-pad mode clicks the focused widget
    bool target = s_ptr_mode ? inside(p, x, y, w, h) : st.focus;
    st.clicked = s_input && (p->down & BTN_A) && target;
    st.held = s_input && (p->held & BTN_A) && (target || s_drag == id);
    Anim* a = anim_of(id);
    a->seen = s_tick;
    a->hot = approach(a->hot, (st.focus || st.hover) ? 1.0f : 0.0f, 16.0f);
    a->press = approach(a->press, st.held ? 1.0f : 0.0f, 24.0f);
    if (st.clicked) a->press = 1;
    st.hot = a->hot;
    st.press = a->press;
    return st;
}

SuState su_slider(int id, float x, float y, float w, float h, float* value) {
    SuState st = su_item(id, x, y, w, h);
    if (s_block) return st;
    s_cur[s_ncur - 1].slider = true;
    const Pad* p = &g_pad[0];
    if (st.clicked) s_drag = id;
    if (s_drag == id && (p->held & BTN_A) && p->ptr_valid) *value = saturate((p->px - x) / w);
    if (st.focus && s_input) {
        if (p->held & BTN_LEFT) *value = saturate(*value - 0.012f);
        if (p->held & BTN_RIGHT) *value = saturate(*value + 0.012f);
    }
    return st;
}

void su_end(void) {
    const Pad* p = &g_pad[0];
    if (s_input && (p->down & (BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT)) && s_ncur > 0) {
        const Wid* f = NULL;
        for (int i = 0; i < s_ncur; i++) if (s_cur[i].id == s_focus) f = &s_cur[i];
        // sliders keep left/right for themselves
        bool slider = f && f->slider && (p->down & (BTN_LEFT | BTN_RIGHT));
        if (!f) {
            s_focus = s_cur[0].id;
        } else if (!slider) {
            float dx = (p->down & BTN_RIGHT) ? 1 : (p->down & BTN_LEFT) ? -1 : 0;
            float dy = (p->down & BTN_DOWN) ? 1 : (p->down & BTN_UP) ? -1 : 0;
            float fx = f->x + f->w * 0.5f, fy = f->y + f->h * 0.5f;
            float best = 1e9f;
            int pick = -1;
            for (int i = 0; i < s_ncur; i++) {
                const Wid* c = &s_cur[i];
                if (c->id == f->id) continue;
                float cx = c->x + c->w * 0.5f - fx, cy = c->y + c->h * 0.5f - fy;
                float along = cx * dx + cy * dy;
                if (along <= 4) continue;
                float across = fabsf(cx * dy - cy * dx);
                float score = along + across * 2.2f;
                if (score < best) { best = score; pick = c->id; }
            }
            if (pick >= 0) {
                s_focus = pick;
                sfx_play(SFX_UI_MOVE, 0.4f, 1.05f, 0);
            }
        }
    }
    memcpy(s_prev, s_cur, sizeof(Wid) * s_ncur);
    s_nprev = s_ncur;
}

// ------------------------------------------------------------------ drawing

// d2_rrect_outline needs matching corner segment counts inside and out, or it fills the
// whole rect: radius 5 works for 1 px rules and 5.5 for 2 px rings
void su_panel(float x, float y, float w, float h) {
    d2_shadow(x, y + 3, w, h, 5, 10, rgba(10, 24, 50, 36));
    d2_rrect(x, y, w, h, 5, SU_PANEL);
    d2_rrect_outline(x, y, w, h, 5, 1, SU_RULE);
}

// cards: hover is a soft accent glow around the card, selection a solid accent base bar and
// a check badge, so the two never look alike
void su_card(float x, float y, float w, float h, const SuState* s, bool selected) {
    float hot = s ? s->hot : 0, g = hot * 2.0f - (s ? s->press : 0) * 2.0f;
    x -= g; y -= g; w += g * 2; h += g * 2;
    d2_shadow(x, y + 2, w, h, 5, 6 + hot * 6, rgba(10, 24, 50, (u8)(28 + hot * 24)));
    if (hot > 0.02f) ui_focus_ring(x, y, w, h, 5, hot);
    d2_rrect_grad(x, y, w, h, 5, rgb(255, 255, 255), rgb(236, 240, 245));
    d2_rrect_outline(x, y, w, h, 5, 1, SU_RULE);
    if (selected) {
        d2_rect(x + 6, y + h - 5, w - 12, 4, SU_ACCENT);
        d2_circle(x + w - 13, y + 13, 10, SU_ACCENT);
        ui_check(x + w - 13, y + 13, 9, WHITE);
    }
}

// buttons speak the front end's language: angled broadcast bars with caps labels
void su_button(float x, float y, float w, float h, const SuState* s, const char* label, int style) {
    float g = s->hot * 2.0f - s->press * 2.5f;
    x -= g; y -= g * 0.5f; w += g * 2; h += g;
    float sk = h * 0.24f;
    GXColor top, bot, ink;
    if (style == 1) { top = UI_ACCENT_LT; bot = UI_ACCENT_DK; ink = WHITE; }
    else if (style == 2) { top = UI_DARK2; bot = UI_DARK; ink = WHITE; }
    else { top = UI_PANEL_TOP; bot = rgb(232, 236, 241); ink = UI_INK; }
    ui_skew_shadow(x, y, w, h, sk, 1);
    if (s->hot > 0.02f) d2_skew_rect(x - 4, y - 4, w + 8, h + 8, sk, with_alpha(UI_ACCENT, s->hot * 0.85f));
    d2_skew_rect_grad(x, y, w, h, sk, top, bot);
    if (style == 0) d2_skew_rect(x, y + h - 3, w, 3, sk * 0.1f, rgb(214, 220, 228));
    float size = ui_display_fit(label, 21, w - sk * 2 - 16);
    ui_display(label, x + w * 0.5f, y + h * 0.52f, size, ALIGN_CENTER, ink, NO_OUTLINE);
}

void su_lock_badge(float cx, float cy, float s) {
    d2_circle(cx, cy + s * 0.04f, s * 0.62f, rgba(10, 20, 40, 70));
    d2_circle(cx, cy, s * 0.6f, rgb(44, 50, 62));
    d2_ring(cx, cy - s * 0.12f, s * 0.2f, s * 0.08f, -PI_F * 0.5f, PI_F * 0.5f, WHITE);
    d2_rrect(cx - s * 0.26f, cy - s * 0.1f, s * 0.52f, s * 0.38f, s * 0.06f, WHITE);
    d2_circle(cx, cy + s * 0.07f, s * 0.05f, rgb(44, 50, 62));
}

void su_star_cost(float x, float y, int stars, float size, GXColor c) {
    d2_star(x + size * 0.5f, y, size * 0.5f, 0, rgb(255, 196, 41));
    char buf[8];
    snprintf(buf, sizeof buf, "%d", stars);
    text_font(FONT_DISPLAY);
    text_draw(buf, x + size * 1.15f, y + 1, size * 1.05f, ALIGN_LEFT, c, NO_OUTLINE);
    text_font(FONT_UI);
}
