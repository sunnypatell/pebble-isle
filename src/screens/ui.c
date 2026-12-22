// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "ui.h"
#include "../core/pebs_internal.h"
#include "../core/version.h"

#include <ctype.h>
#include <stdio.h>

// ---------------------------------------------------------------- bot targets

#define MAX_TARGETS 96
typedef struct { const char* id; float x, y, w, h; u32 frame; } Target;
static Target s_tg[MAX_TARGETS];
static int s_ntg;

void ui_target(const char* id, float x, float y, float w, float h) {
    if (!id || !test_active()) return;
    u32 f = gfx_frame_count();
    int slot = -1;
    for (int i = 0; i < s_ntg; i++)
        if (!strcmp(s_tg[i].id, id)) { slot = i; break; }
    if (slot < 0) {
        for (int i = 0; i < s_ntg && slot < 0; i++)
            if (f - s_tg[i].frame > 2) slot = i;
        if (slot < 0 && s_ntg < MAX_TARGETS) slot = s_ntg++;
        if (slot < 0) return;
    }
    s_tg[slot] = (Target){id, x, y, w, h, f};
}

bool ui_target_find(const char* id, float* x, float* y, float* w, float* h) {
    u32 f = gfx_frame_count();
    for (int i = 0; i < s_ntg; i++)
        if (!strcmp(s_tg[i].id, id) && f - s_tg[i].frame <= 1) {
            *x = s_tg[i].x; *y = s_tg[i].y; *w = s_tg[i].w; *h = s_tg[i].h;
            return true;
        }
    return false;
}

// ---------------------------------------------------------------- buttons

void ui_btn(UiBtn* b, const char* id, float x, float y, float w, float h, float delay) {
    b->id = id; b->x = x; b->y = y; b->w = w; b->h = h; b->delay = delay;
}

float ui_appear(float delay) { return saturate((app_scene_time() - delay) / 0.3f); }

bool ui_btn_contains(const UiBtn* b, float px, float py) {
    return px >= b->x && px <= b->x + b->w && py >= b->y && py <= b->y + b->h;
}

// quick dip, soft settle
static float press_curve(float t) {
    if (t < 0) return 0;
    if (t < 0.05f) return t / 0.05f;
    float u = (t - 0.05f) / 0.2f;
    return u >= 1 ? 0 : 1 - ease_out_cubic(u);
}

UiXf ui_btn_xf(const UiBtn* b) {
    UiXf xf;
    float ap = ui_appear(b->delay);
    float e = ease_out_cubic(ap);
    float pc = b->press_t >= 0 ? press_curve(app_time() - b->press_t) : 0;
    float grow = (1 + 0.03f * b->hover) * (1 - 0.04f * pc);
    xf.slide = (1 - e) * 46;
    xf.cx = b->x + b->w * 0.5f + xf.slide;
    xf.cy = b->y + b->h * 0.5f;
    xf.sx = grow;
    xf.sy = grow;
    xf.a = saturate(ap * 1.8f) * (b->enabled ? 1.0f : 0.55f) * (1 - b->hide);
    return xf;
}

#define DPAD (BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT)
static bool s_pointing;
static float s_anchor_x[MAX_PLAYERS], s_anchor_y[MAX_PLAYERS];

bool ui_pointing(void) { return s_pointing; }

// a remote held still jitters by a few pixels: only a move away from where the d-pad took over counts
void ui_input_tick(void) {
    static bool primed;
    bool dpad = !primed, moved = false;
    primed = true;
    for (int c = 0; c < MAX_PLAYERS; c++) {
        const Pad* p = &g_pad[c];
        if (!p->connected) continue;
        dpad |= (p->down & DPAD) != 0;
        moved |= p->ptr_valid && fabsf(p->px - s_anchor_x[c]) + fabsf(p->py - s_anchor_y[c]) > 14;
    }
    if (dpad) s_pointing = false;
    else if (moved) s_pointing = true;
    if (!s_pointing && !dpad) return;
    for (int c = 0; c < MAX_PLAYERS; c++) { s_anchor_x[c] = g_pad[c].px; s_anchor_y[c] = g_pad[c].py; }
}

void ui_nav_init(UiNav* nav, UiBtn* b, int n, int focus, int pad) {
    memset(nav, 0, sizeof *nav);
    nav->b = b; nav->n = n; nav->focus = nav->last = focus; nav->pad = pad; nav->dpad_pad = -1; nav->clicked_pad = -1;
    nav->fallback = -1;
    nav->dpad = !s_pointing;
    for (int i = 0; i < n; i++) { b[i].hover = 0; b[i].press_t = -1; b[i].enabled = true; b[i].confirm = b[i].dpad_only = false; }
}

static bool pad_ok(int want, int c) { return g_pad[c].connected && (want < 0 || want == c); }
static bool can_focus(const UiNav* nav, int i) { return i >= 0 && i < nav->n && nav->b[i].enabled && nav->b[i].x > -500; }

// the closest item the focus may rest on, for when the focused one was switched off or taken away
static int nearest(const UiNav* nav, int from) {
    int best = -1;
    float best_d = 1e9f;
    for (int i = 0; i < nav->n; i++) {
        if (!can_focus(nav, i)) continue;
        if (from < 0 || from >= nav->n) return i;
        const UiBtn *a = &nav->b[from], *o = &nav->b[i];
        float d = fabsf(o->x + o->w * 0.5f - a->x - a->w * 0.5f) + 2 * fabsf(o->y + o->h * 0.5f - a->y - a->h * 0.5f);
        if (d < best_d) { best_d = d; best = i; }
    }
    return best;
}

static int dpad_move(UiNav* nav, float dx, float dy) {
    if (!can_focus(nav, nav->focus)) return can_focus(nav, nav->last) ? nav->last : nearest(nav, nav->last);
    UiBtn* f = &nav->b[nav->focus];
    float fx = f->x + f->w * 0.5f, fy = f->y + f->h * 0.5f;
    int best = nav->focus;
    float best_s = 1e9f;
    for (int i = 0; i < nav->n; i++) {
        if (i == nav->focus || !can_focus(nav, i)) continue;
        UiBtn* o = &nav->b[i];
        float ox = o->x + o->w * 0.5f - fx, oy = o->y + o->h * 0.5f - fy;
        float along = ox * dx + oy * dy, across = fabsf(ox * dy - oy * dx);
        // overlapping on the cross axis counts as perfectly aligned
        if (dx != 0 && o->y < f->y + f->h && o->y + o->h > f->y) across = 0;
        if (dy != 0 && o->x < f->x + f->w && o->x + o->w > f->x) across = 0;
        if (along <= 4) continue;
        float s = along + across * 2.2f;
        if (s < best_s) { best_s = s; best = i; }
    }
    return best;
}

static int hit(UiNav* nav, float px, float py) {
    for (int i = 0; i < nav->n; i++)
        if (!nav->b[i].dpad_only && ui_appear(nav->b[i].delay) >= 0.5f && ui_btn_contains(&nav->b[i], px, py)) return i;
    return -1;
}

int ui_nav(UiNav* nav) {
    int clicked = -1;
    int prev = nav->focus;
    bool stepped = false;
    ui_input_tick();
    nav->dpad = !s_pointing;
    // a nav that sat idle (say under a dialog) re-hovers without a sound when it resumes
    static u32 last_seen[64];
    u32 slot = ((u32)(uintptr_t)nav >> 3) & 63, now = gfx_frame_count();
    bool resumed = now - last_seen[slot] > 2;
    last_seen[slot] = now;
    // with several pointers out, the one that moves decides; a resting one keeps what it is on
    int hovered = -1;
    float lead = -1;
    for (int c = 0; c < MAX_PLAYERS; c++) {
        const Pad* p = &g_pad[c];
        if (!pad_ok(nav->pad, c) || !p->ptr_valid) continue;
        int h = hit(nav, p->px, p->py);
        if (!can_focus(nav, h)) continue;
        float m = fabsf(p->pvx) + fabsf(p->pvy) + (h == nav->focus ? 0.6f : 0);
        if (m > lead) { lead = m; hovered = h; }
    }
    if (!nav->dpad) nav->focus = hovered;
    else if (nav->focus >= 0 && !can_focus(nav, nav->focus)) nav->focus = nearest(nav, nav->focus);
    if (nav->focus >= 0) nav->last = nav->focus;
    else if (nav->dpad) nav->focus = can_focus(nav, nav->last) ? nav->last : -1;

    for (int c = 0; c < MAX_PLAYERS; c++) {
        if (!pad_ok(nav->pad, c) || (nav->mute & (1u << c))) continue;
        bool steers = nav->dpad_pad < 0 || nav->dpad_pad == c;
        u32 d = steers ? g_pad[c].down & ~nav->ignore : 0;
        float dx = 0, dy = 0;
        if (d & BTN_LEFT) dx = -1;
        else if (d & BTN_RIGHT) dx = 1;
        else if (d & BTN_UP) dy = -1;
        else if (d & BTN_DOWN) dy = 1;
        if (dx != 0 || dy != 0) {
            bool was = prev >= 0;
            // the first press after pointing only brings the highlight back
            int nf = was ? dpad_move(nav, dx, dy) : nav->focus >= 0 ? nav->focus : dpad_move(nav, dx, dy);
            stepped = true;
            if (nf == nav->focus && was) sfx_play(SFX_UI_ERROR, 0.2f, 1.3f, 0);
            nav->focus = nf;
            if (nf >= 0) nav->last = nf;
        } else if (g_pad[c].down & BTN_A) {
            int target = -1;
            if (nav->dpad) target = steers ? nav->focus : -1;
            else if (g_pad[c].ptr_valid) target = hit(nav, g_pad[c].px, g_pad[c].py);
            if (target < 0 && nav->fallback >= 0 && nav->b[nav->fallback].enabled) target = nav->fallback;
            if (target >= 0 && target < nav->n) {
                nav->b[target].press_t = app_time();
                if (nav->b[target].enabled) {
                    clicked = target;
                    nav->clicked_pad = c;
                    nav->focus = target;
                    if (nav->b[target].confirm) sfx_play(SFX_UI_CONFIRM, 0.8f, 1, 0);
                    else if (!nav->quiet_click) sfx_play(SFX_UI_SELECT, 0.75f, 1, 0);
                } else {
                    sfx_play(SFX_UI_ERROR, 0.5f, 1, 0);
                }
                break;
            }
        }
    }
    // the highlight coming back because someone took up the d-pad is no move of its own
    if (nav->focus != prev && nav->focus >= 0 && (stepped || !nav->dpad) && !nav->silent && !resumed && clicked < 0) sfx_play(SFX_UI_MOVE, 0.45f, 1, 0);
    for (int i = 0; i < nav->n; i++) {
        UiBtn* b = &nav->b[i];
        b->hover = approach(b->hover, i == nav->focus ? 1.0f : 0.0f, 20.0f);
        ui_target(b->id, b->x, b->y, b->w, b->h);
    }
    nav->mute = 0;
    return clicked;
}

void ui_outline(float x, float y, float w, float h, float r, float t, GXColor c) {
    if (c.a == 0 || w <= 0 || h <= 0) return;
    d2_rrect_outline(x, y, w, h, minf(r, minf(w, h) * 0.5f), t, c);
}

void ui_skew_shadow(float x, float y, float w, float h, float sk, float a) {
    if (a <= 0.01f) return;
    d2_skew_shadow(x + 1, y + 4, w, h, sk, 0, 10, rgba(0, 16, 40, (u8)(66 * a)));
}

void ui_slab(float x, float y, float w, float h, float sk, float g, GXColor c) {
    float lean = sk / h, gx = g * sqrtf(1 + lean * lean);
    d2_skew_rect(x - g * lean - gx, y - g, w + 2 * gx, h + 2 * g, sk + 2 * g * lean, c);
}

// an accent rim around an angled box, held off it by a thin white line
void ui_slab_focus(float x, float y, float w, float h, float sk, float a) {
    if (a <= 0.01f) return;
    ui_slab(x, y, w, h, sk, 7.5f, rgba(41, 182, 236, (u8)(70 * a)));
    ui_slab(x, y, w, h, sk, 5, with_alpha(UI_ACCENT, a));
    ui_slab(x, y, w, h, sk, 2, with_alpha(WHITE, a));
}

// accent band with a soft halo, drawn only outside the element so it never tints it
void ui_focus_ring(float x, float y, float w, float h, float r, float a) {
    if (a <= 0.01f) return;
    ui_outline(x - 9, y - 9, w + 18, h + 18, r + 9, 3, rgba(41, 182, 236, (u8)(40 * a)));
    ui_outline(x - 6.5f, y - 6.5f, w + 13, h + 13, r + 6.5f, 3, rgba(41, 182, 236, (u8)(80 * a)));
    ui_outline(x - 3.5f, y - 3.5f, w + 7, h + 7, r + 3.5f, 3, with_alpha(UI_ACCENT, a));
}

void ui_plate(float x, float y, float w, float h, int icon, bool light, bool enabled, float hot, float a) {
    if (a <= 0.01f) return;
    GXColor base = light ? rgb(248, 250, 252) : UI_DARK2, ink = light ? UI_INK : WHITE;
    if (!enabled) { base = light ? rgba(248, 250, 252, 110) : UI_FILL; ink = light ? rgba(26, 32, 44, 110) : UI_INK_FAINT; hot = 0; }
    if (hot > 0.02f) ui_outline(x - 3, y - 3, w + 6, h + 6, 7, 2, ui_fade(UI_ACCENT, a * hot));
    d2_rrect(x, y, w, h, 4, ui_fade(color_lerp(base, rgba(41, 182, 236, base.a), hot), a));
    ink = ui_fade(light ? color_lerp(ink, WHITE, hot) : ink, a);
    float cx = x + w * 0.5f, cy = y + h * 0.5f, s = minf(w, h) * 0.21f, t = maxf(2, s * 0.42f);
    if (icon == UI_PREV || icon == UI_NEXT) {
        ui_chevron(cx + (icon == UI_NEXT ? 0.5f : -0.5f), cy, s * 2.9f, icon == UI_NEXT ? 1 : -1, t, ink);
        return;
    }
    d2_rect(cx - s, cy - t * 0.5f, s * 2, t, ink);
    if (icon == UI_PLUS) d2_rect(cx - t * 0.5f, cy - s, t, s * 2, ink);
}

void ui_button(const UiBtn* b, const char* label, int style, int glyph, bool focused) {
    UiXf xf = ui_btn_xf(b);
    if (xf.a <= 0.01f) return;
    float w = b->w * xf.sx, h = b->h * xf.sy, x = xf.cx - w * 0.5f, y = xf.cy - h * 0.5f;
    float sk = h * 0.24f;
    GXColor top, bot, fg;
    switch (style) {
        case UI_PRIMARY: top = UI_ACCENT_LT; bot = UI_ACCENT_DK; fg = WHITE; break;
        case UI_DANGER: top = rgb(240, 100, 96); bot = rgb(196, 46, 52); fg = WHITE; break;
        case UI_DARK_BTN: top = UI_DARK2; bot = UI_DARK; fg = WHITE; break;
        default: top = UI_PANEL_TOP; bot = rgb(232, 236, 241); fg = UI_INK; break;
    }
    if (!b->enabled) { top = rgb(236, 238, 242); bot = rgb(222, 226, 232); fg = UI_INK_FAINT; }
    ui_skew_shadow(x, y, w, h, sk, xf.a);
    if (style == UI_SECONDARY || !b->enabled) ui_slab(x, y, w, h, sk, 1, ui_fade(UI_BORDER, xf.a));
    if (focused) ui_slab_focus(x, y, w, h, sk, b->hover * xf.a);
    d2_skew_rect_grad(x, y, w, h, sk, ui_fade(top, xf.a), ui_fade(bot, xf.a));
    // light falls on the upper half, inside the same slant
    if (style != UI_SECONDARY && b->enabled)
        d2_skew_rect_grad(x + sk * 0.5f, y, w, h * 0.5f, sk * 0.5f, rgba(255, 255, 255, (u8)(46 * xf.a)), rgba(255, 255, 255, (u8)(10 * xf.a)));
    float s = minf(h * 0.5f, 26), gw = glyph >= 0 ? s * 1.25f : 0;
    s = ui_display_fit(label, s, b->w - sk - 20 - gw);
    float tx = xf.cx + sk * 0.5f - (ui_display_width(label, s) + gw) * 0.5f;
    if (glyph >= 0) {
        float was = d2_glyph_alpha(xf.a);
        d2_button_glyph(glyph, tx + gw * 0.36f, xf.cy, s * 0.95f);
        d2_glyph_alpha(was);
    }
    ui_display(label, tx + gw, xf.cy, s, ALIGN_LEFT, ui_fade(fg, xf.a), NO_OUTLINE);
}

// ---------------------------------------------------------------- panels & text

void ui_panel(float x, float y, float w, float h, float r, float a) {
    if (a <= 0.01f) return;
    d2_shadow(x, y + 5, w, h, r, 18, ui_fade(UI_SHADOW, a));
    d2_rrect_grad(x, y, w, h, r, ui_fade(UI_PANEL_TOP, a), ui_fade(UI_PANEL_BOT, a));
    ui_outline(x, y, w, h, r, 1, ui_fade(UI_BORDER, a));
}

static void upper(char* out, int n, const char* s) {
    int i = 0;
    for (; s && s[i] && i < n - 1; i++) out[i] = (char)toupper((unsigned char)s[i]);
    out[i] = 0;
}

void ui_display(const char* s, float x, float y, float size, int align, GXColor fill, GXColor outline) {
    char up[96];
    upper(up, sizeof up, s);
    text_font(FONT_DISPLAY);
    text_draw(up, x, y, size, align, fill, outline);
    text_font(FONT_UI);
}

float ui_display_width(const char* s, float size) {
    char up[96];
    upper(up, sizeof up, s);
    text_font(FONT_DISPLAY);
    float w = text_width(up, size);
    text_font(FONT_UI);
    return w;
}

float ui_display_fit(const char* s, float size, float max_w) {
    float w = ui_display_width(s, size);
    return w > max_w && w > 0 ? size * max_w / w : size;
}

float ui_row_display_fit(const char* const* s, int n, float size, float max_w) {
    for (int i = 0; i < n; i++) if (s[i]) size = minf(size, ui_display_fit(s[i], size, max_w));
    return size;
}

float ui_row_fit(const char* const* s, int n, float size, float max_w) {
    for (int i = 0; i < n; i++) if (s[i]) size = minf(size, ui_fit(s[i], size, max_w));
    return size;
}

float ui_caps_width(const char* s, float size) {
    char up[96];
    upper(up, sizeof up, s);
    int n = strlen(up);
    float total = 0;
    for (int i = 0; i < n; i++) { char ch[2] = {up[i], 0}; total += text_width(ch, size) + (i < n - 1 ? size * 0.12f : 0); }
    return total;
}

void ui_caps(const char* s, float x, float y, float size, int align, GXColor fill) {
    char up[96];
    upper(up, sizeof up, s);
    float track = size * 0.12f, total = 0;
    int n = strlen(up);
    for (int i = 0; i < n; i++) { char ch[2] = {up[i], 0}; total += text_width(ch, size) + (i < n - 1 ? track : 0); }
    float pen = x - total * 0.5f * align;
    for (int i = 0; i < n; i++) {
        char ch[2] = {up[i], 0};
        text_draw(ch, pen, y, size, ALIGN_LEFT, fill, NO_OUTLINE);
        pen += text_width(ch, size) + track;
    }
}

void ui_header(const char* title, const char* sub) {
    float a = ui_appear(0), e = ease_out_cubic(a);
    float x0 = UI_MX, y = UI_SAFE_Y, h = 46;
    float tw = ui_display_width(title, 30);
    float barw = x0 + tw + 30;
    float slide = (1 - e) * -(barw + 60);
    ui_skew_shadow(-20 + slide, y, barw + 20, h, 12, a);
    d2_skew_rect_grad(-20 + slide, y, barw + 20, h, 12, ui_fade(UI_DARK2, a), ui_fade(UI_DARK, a));
    d2_skew_rect(barw + 4 + slide, y, 9, h, 12, ui_fade(UI_ACCENT, a));
    bool was = d2_safe_exempt(true);
    d2_safe_exempt(was || e < 0.999f);   // the title slides in from beyond the left edge
    ui_display(title, x0 + slide, y + h * 0.5f, 30, ALIGN_LEFT, ui_fade(WHITE, a), NO_OUTLINE);
    d2_safe_exempt(was);
    if (sub && *sub) {
        float sa = ui_appear(0.08f), se = ease_out_cubic(sa);
        float sw = text_width(sub, 16) + 34, sx = barw + 22 - (1 - se) * 40, sh = h - 14;
        d2_skew_rect(sx, y + 7, sw, sh, 8, rgba(255, 255, 255, (u8)(236 * sa)));
        text_draw(sub, sx + 15, y + h * 0.5f, 16, ALIGN_LEFT, ui_fade(UI_INK, sa), NO_OUTLINE);
    }
}

void ui_tag(const char* title, float x, float y, float a) {
    d2_skew_rect(x - 4, y, ui_display_width(title, 19) + 30, 27, 7, ui_fade(UI_DARK, a));
    ui_display(title, x + 11, y + 13.5f, 19, ALIGN_LEFT, ui_fade(WHITE, a), NO_OUTLINE);
}

void ui_footer(const char* hints) {
    float a = ui_appear(0.12f), e = ease_out_cubic(a);
    float s = 16;
    float w = hud_glyph_text_width(hints, s) + 44, h = 36;
    float x = UI_W - UI_MX - w + (1 - e) * 40, y = UI_BOTTOM - h;
    ui_skew_shadow(x, y, w, h, 8, a);
    d2_skew_rect(x, y, w, h, 8, rgba(255, 255, 255, (u8)(242 * a)));
    d2_skew_rect(x - 9, y, 6, h, 8, ui_fade(UI_ACCENT, a));
    hud_glyph_text(hints, x + 22, y + h * 0.5f, s, ALIGN_LEFT, ui_fade(UI_INK, a), NO_OUTLINE);
}

float ui_fit(const char* s, float size, float max_w) {
    float w = text_width(s, size);
    return w > max_w && w > 0 ? size * max_w / w : size;
}

// word wrap into at most 8 lines, each as full as it gets
static int wrap_greedy(const char* s, float size, float max_w, char lines[8][96]) {
    int n = 0;
    char cur[96] = "";
    const char* p = s;
    while (*p && n < 8) {
        while (*p == ' ') p++;
        const char* e = p;
        while (*e && *e != ' ' && *e != '\n') e++;
        char word[64];
        int wl = (int)(e - p) < 63 ? (int)(e - p) : 63;
        memcpy(word, p, wl);
        word[wl] = 0;
        char trial[192];
        snprintf(trial, sizeof trial, "%s%s%s", cur, cur[0] ? " " : "", word);
        if (cur[0] && text_width(trial, size) > max_w) {
            snprintf(lines[n++], 96, "%s", cur);
            snprintf(cur, sizeof cur, "%s", word);
        } else {
            snprintf(cur, sizeof cur, "%.95s", trial);
        }
        p = e;
        if (*p == '\n') { if (n < 8) snprintf(lines[n++], 96, "%s", cur); cur[0] = 0; p++; }
    }
    if (cur[0] && n < 8) snprintf(lines[n++], 96, "%s", cur);
    return n;
}

// a paragraph that would end on a leftover word is set narrower. kept per text: it takes a few passes
static int wrap_lines(const char* s, float size, float max_w, char lines[8][96]) {
    int n = wrap_greedy(s, size, max_w, lines);
    if (n < 2 || text_width(lines[n - 1], size) > max_w * 0.45f || strchr(s, '\n')) return n;
    static struct { u32 key; float w; } memo[16];
    u32 key = 2166136261u ^ (u32)(size * 16) ^ ((u32)max_w << 12);
    for (const char* p = s; *p; p++) key = (key ^ (u8)*p) * 16777619u;
    int k = key & 15;
    if (memo[k].key != key) {
        float lo = max_w * 0.5f, hi = max_w;
        for (int i = 0; i < 6; i++) {
            float mid = (lo + hi) * 0.5f;
            if (wrap_greedy(s, size, mid, lines) > n) lo = mid;
            else hi = mid;
        }
        memo[k].key = key;
        memo[k].w = hi;
    }
    return wrap_greedy(s, size, memo[k].w, lines);
}

int ui_wrap_count(const char* s, float size, float max_w) {
    char lines[8][96];
    return wrap_lines(s, size, max_w, lines);
}

const char* ui_sentences(const char* s, float size, float max_w, int lines) {
    static char out[256];
    if (ui_wrap_count(s, size, max_w) <= lines) return s;
    snprintf(out, sizeof out, "%s", s);
    for (int n = (int)strlen(out) - 1; n > 0; n--) {
        if (out[n - 1] != '.' || out[n] != ' ') continue;
        out[n] = 0;
        if (ui_wrap_count(out, size, max_w) <= lines) break;
    }
    return out;
}

float ui_wrap_n(const char* s, float x, float y, float size, float max_w, float lh, int align, GXColor fill, int max_lines) {
    char lines[8][96];
    int n = wrap_lines(s, size, max_w, lines);
    if (n > max_lines && max_lines > 0) {
        n = max_lines;
        // trim the last kept line until it fits with an ellipsis
        char* l = lines[n - 1];
        int len = strlen(l);
        while (len > 0) {
            char t[100];
            snprintf(t, sizeof t, "%.*s...", len, l);
            if (text_width(t, size) <= max_w) { snprintf(l, 96, "%.95s", t); break; }
            while (len > 0 && l[len - 1] != ' ') len--;
            while (len > 0 && l[len - 1] == ' ') len--;
        }
    }
    for (int i = 0; i < n; i++) text_draw(lines[i], x, y + i * lh, size, align, fill, NO_OUTLINE);
    return n;
}

float ui_wrap(const char* s, float x, float y, float size, float max_w, float lh, int align, GXColor fill, GXColor outline) {
    char lines[8][96];
    int n = wrap_lines(s, size, max_w, lines);
    for (int i = 0; i < n; i++) text_draw(lines[i], x, y + i * lh, size, align, fill, outline);
    return n;
}

void ui_fmt_int(char* out, int n, int v) {
    char raw[16];
    snprintf(raw, sizeof raw, "%d", v < 0 ? -v : v);
    int len = strlen(raw), o = 0;
    if (v < 0 && o < n - 1) out[o++] = '-';
    for (int i = 0; i < len && o < n - 1; i++) {
        out[o++] = raw[i];
        int left = len - 1 - i;
        if (left > 0 && left % 3 == 0 && o < n - 1) out[o++] = ',';
    }
    out[o] = 0;
}

// each game formats its own units when it can; otherwise follow progress.c's conventions
// (paint is tenths of a percent, glide is 600000 - finish ms)
void ui_fmt_record(char* out, int n, const GameDef* g, int score) {
    char num[16];
    if (g && g->format_score) {
        g->format_score(score, out, n);
        return;
    }
    const char* id = g ? g->id : "";
    if (!strcmp(id, "paint")) {
        snprintf(out, n, "%d.%d%%", score / 10, score % 10);
    } else if (!strcmp(id, "glide")) {
        int ms = 600000 - score;
        if (ms < 0) ms = 0;
        snprintf(out, n, "%d:%02d.%02d", ms / 60000, (ms / 1000) % 60, (ms / 10) % 100);
    } else if (!strcmp(id, "spot")) {
        snprintf(out, n, "%d %s", score, score == 1 ? "level" : "levels");
    } else {
        ui_fmt_int(num, sizeof num, score);
        snprintf(out, n, "%s pts", num);
    }
}

// ---------------------------------------------------------------- little drawings

void ui_check(float cx, float cy, float s, GXColor c) {
    float w = s * 0.15f;
    d2_line(cx - s * 0.3f, cy + s * 0.02f, cx - s * 0.08f, cy + s * 0.24f, w, c);
    d2_line(cx - s * 0.08f, cy + s * 0.24f, cx + s * 0.32f, cy - s * 0.2f, w, c);
    d2_circle(cx - s * 0.08f, cy + s * 0.24f, w * 0.5f, c);
}

void ui_chevron(float cx, float cy, float s, int dir, float thick, GXColor c) {
    float d = (float)dir;
    d2_line(cx - d * s * 0.18f, cy - s * 0.34f, cx + d * s * 0.2f, cy, thick, c);
    d2_line(cx + d * s * 0.2f, cy, cx - d * s * 0.18f, cy + s * 0.34f, thick, c);
    d2_circle(cx + d * s * 0.2f, cy, thick * 0.5f, c);
}

void ui_trophy(float cx, float cy, float s, float a) {
    GXColor g0 = ui_fade(rgb(252, 214, 96), a), g1 = ui_fade(rgb(234, 168, 40), a), dk = ui_fade(rgb(196, 128, 24), a);
    d2_ring(cx - s * 0.33f, cy - s * 0.2f, s * 0.15f, s * 0.06f, -PI_F, 0, dk);
    d2_ring(cx + s * 0.33f, cy - s * 0.2f, s * 0.15f, s * 0.06f, 0, PI_F, dk);
    float bowl[12] = {cx - s * 0.34f, cy - s * 0.4f, cx + s * 0.34f, cy - s * 0.4f, cx + s * 0.29f, cy - s * 0.1f,
                      cx + s * 0.12f, cy + s * 0.06f, cx - s * 0.12f, cy + s * 0.06f, cx - s * 0.29f, cy - s * 0.1f};
    d2_poly(bowl, 6, g1);
    float hi[8] = {cx - s * 0.27f, cy - s * 0.38f, cx - s * 0.12f, cy - s * 0.38f, cx - s * 0.07f, cy - s * 0.02f, cx - s * 0.17f, cy - s * 0.08f};
    d2_poly(hi, 4, g0);
    d2_rect(cx - s * 0.045f, cy + s * 0.04f, s * 0.09f, s * 0.16f, dk);
    d2_rrect(cx - s * 0.19f, cy + s * 0.18f, s * 0.38f, s * 0.09f, s * 0.02f, g1);
    d2_rrect(cx - s * 0.24f, cy + s * 0.26f, s * 0.48f, s * 0.12f, s * 0.02f, ui_fade(rgb(60, 66, 80), a));
}

void ui_gear(float cx, float cy, float r, float ang, GXColor c, GXColor hole) {
    for (int i = 0; i < 8; i++) {
        float a = ang + TAU_F * i / 8;
        d2_rrect_rot(cx + sinf(a) * r * 0.86f, cy - cosf(a) * r * 0.86f, r * 0.34f, r * 0.4f, r * 0.05f, a, c);
    }
    d2_circle(cx, cy, r * 0.82f, c);
    d2_circle(cx, cy, r * 0.34f, hole);
}

void ui_dice(float cx, float cy, float s, float ang, float a) {
    d2_rrect_rot(cx + 1, cy + 2, s + 2, s + 2, s * 0.17f, ang, ui_fade(UI_BORDER, a));
    d2_rrect_rot(cx, cy, s, s, s * 0.16f, ang, ui_fade(WHITE, a));
    float c = cosf(ang), sn = sinf(ang);
    static const float pips[5][2] = {{0, 0}, {-0.25f, -0.25f}, {0.25f, 0.25f}, {0.25f, -0.25f}, {-0.25f, 0.25f}};
    for (int i = 0; i < 5; i++) {
        float px = pips[i][0] * s, py = pips[i][1] * s;
        d2_circle(cx + px * c - py * sn, cy + px * sn + py * c, s * 0.085f, ui_fade(UI_INK, a));
    }
}

// the same lockup as the boot splash (title, cyan underline, spaced tag) so the title
// screen reads as its continuation. cx is the center of the title, cy its middle
void ui_wordmark(float cx, float cy, float size, float appear, bool on_photo) {
    GXColor ink = on_photo ? WHITE : UI_INK;
    float e = ease_out_cubic(saturate(appear * 1.6f));
    float bar = ease_out_cubic(saturate((appear - 0.15f) * 2.0f));
    float tag = saturate((appear - 0.35f) * 2.5f);
    text_font(FONT_DISPLAY);
    float ww = text_width(PI_TITLE, size);
    d2_skew_rect(cx - ww * 0.5f - size * 0.077f, cy + size * 0.4f, ww * 0.62f * bar, size * 0.067f, -size * 0.058f, ui_fade(UI_ACCENT, e));
    float ty = cy - size * 0.077f + (1 - e) * size * 0.13f;
    if (on_photo) text_draw_shadowed(PI_TITLE, cx, ty, size, ALIGN_CENTER, ui_fade(ink, e), NO_OUTLINE);
    else text_draw(PI_TITLE, cx, ty, size, ALIGN_CENTER, ui_fade(ink, e), NO_OUTLINE);
    text_font(FONT_UI);
    if (size < 60) return;   // the tag is unreadable on small lockups
    static const char* t = "PARTY GAMES";
    float ts = size * 0.145f, track = size * 0.048f;
    float x = cx + ww * 0.5f - size * 0.67f;
    for (const char* p = t; *p; p++) {
        char ch[2] = {*p, 0};
        // thin letters over trees and sky: a dark rim keeps them readable on both
        text_draw(ch, x, cy + size * 0.44f, ts, ALIGN_LEFT, ui_fade(ink, (on_photo ? 1 : 0.75f) * tag), on_photo ? rgba(4, 14, 32, (u8)(200 * tag)) : NO_OUTLINE);
        x += text_width(ch, ts) + track;
    }
}

void ui_pointer_slot(int pad, int slot) {
    Pad* p = &g_pad[pad];
    if (!p->connected || !p->ptr_valid) return;
    d2_pointer(p->px, p->py, slot, (p->held & BTN_A) ? 1.0f : 0.0f, 1);
}

// entrance slides start outside the safe area on purpose
void ui_frame_begin(void) {
    ui_input_tick();
    d2_safe_exempt(app_scene_time() < 0.6f || app_transitioning());
    // when the remote that was driving the menus drops, any other remote takes over
    if (!g_pad[flow_lead_pad()].connected)
        for (int c = 0; c < MAX_PLAYERS; c++)
            if (g_pad[c].connected) { flow_set_lead_pad(c); break; }
}

void ui_remote_overlays(void) {
    static float none_t, lost_t, none_a, lost_a;
    static bool by_dpad;
    bool any = false;
    const Pad* lead = &g_pad[flow_lead_pad()];
    for (int c = 0; c < MAX_PLAYERS; c++) any |= g_pad[c].connected;
    none_t = any ? 0 : none_t + DT;
    // someone steering with the d-pad has no need to point anywhere
    if (lead->ptr_valid) by_dpad = false;
    else if (lead->held & DPAD) by_dpad = true;
    lost_t = lead->connected && !lead->ptr_valid && !by_dpad ? lost_t + DT : 0;
    none_a = approach(none_a, none_t > 1.0f ? 1 : 0, 12);
    lost_a = approach(lost_a, lost_t > 1.5f && any ? 1 : 0, 12);
    bool was = d2_safe_exempt(false);
    if (none_a > 0.01f) {
        float a = none_a;
        d2_rect(0, 0, UI_W, UI_H, rgba(6, 11, 22, (u8)(200 * a)));
        float w = 420, h = 120, x = UI_W * 0.5f - w * 0.5f, y = UI_H * 0.5f - h * 0.5f + (1 - a) * 12;
        ui_panel(x, y, w, h, UI_R, a);
        d2_rect(x, y, 5, h, ui_fade(UI_ACCENT, a));
        ui_display("Connect a Wii Remote", x + w * 0.5f, y + 46, 30, ALIGN_CENTER, ui_fade(UI_INK, a), NO_OUTLINE);
        text_draw("Press any button on a remote to continue.", x + w * 0.5f, y + 82, 16, ALIGN_CENTER, ui_fade(UI_INK_SOFT, a), NO_OUTLINE);
    } else if (lost_a > 0.01f) {
        // the pointer is off screen: a quiet reminder where to aim, over the title bar's free end
        float a = lost_a;
        const char* msg = "[PTR] Point the Wii Remote at the screen";
        float w = hud_glyph_text_width(msg, 15) + 44, h = 32, x = UI_W - UI_MX - w - 8, y = UI_SAFE_Y + 7;
        ui_skew_shadow(x, y, w, h, 8, a);
        d2_skew_rect(x, y, w, h, 8, ui_fade(UI_DARK, a));
        d2_skew_rect(x - 9, y, 6, h, 8, ui_fade(UI_ACCENT, a));
        hud_glyph_text(msg, x + 22, y + h * 0.5f, 15, ALIGN_LEFT, ui_fade(WHITE, a), NO_OUTLINE);
    }
    d2_safe_exempt(was);
}

void ui_pointers(int only_pad) {
    ui_remote_overlays();
    for (int c = MAX_PLAYERS - 1; c >= 0; c--)
        if (only_pad < 0 || only_pad == c) ui_pointer_slot(c, c);
}

float ui_crown(const Peb* p) {
    // hats that press the hair flat have a height of their own, the others go by the hair
    static const float hats[PEB_HATS] = {0, 0.17f, 0.22f, 0.20f, 0.16f, 0, 0, 0, 0.33f, 0.215f};
    int hat = p->hat % PEB_HATS;
    float hair = hair_top(p->hair % PEB_HAIRS);
    return hats[hat] > 0 ? hats[hat] : hat == 7 ? hair * 1.1f : hair;
}

void ui_portrait(const Peb* p, PebFace face, float x, float y, float w, float h, float t) {
    Camera saved = *gfx_current_camera();
    gfx_inset_begin(x, y, w, h);
    Build b;
    peb_build(p, &b);
    // something tall sits a little lower in a slightly wider shot; a brim needs the width as well
    float tall = maxf(0, ui_crown(p) * b.head_s - 0.168f), side = p->hat % PEB_HATS == 3 ? 0.265f : 0.235f;
    float span = maxf(0.235f + tall * 0.4f, side * h / maxf(w, 1)), hy = b.head_y - 0.045f + tall * 0.6f, dist = span / tanf(12 * PI_F / 180.0f);
    Camera cam = {{dist * 0.16f, hy + 0.04f, dist}, {0, hy, 0}, {0, 1, 0}, 24, 0.05f, 20};
    gfx_camera(&cam);
    PebPose pose;
    pose_reset(&pose);
    pose.face = face;
    pose.t = t;
    Mtx m;
    mtx_trs(m, v3(0, 0, 0), 0.22f + 0.06f * sinf(t * 0.7f), v3(1, 1, 1));
    int lod = h > 200 ? PL_HERO : h > 90 ? PL_FULL : PL_MED;
    peb_draw_ex(p, &pose, m, lod, h > 260 ? PL_HERO : lod, DRAW_STATELESS | DRAW_BUST);
    gfx_inset_end();
    gfx_camera(&saved);
    d2_begin();
}

void ui_avatar(const Peb* p, PebFace face, float cx, float cy, float r, GXColor ring, float a) {
    if (a <= 0.01f) return;
    GXColor rc = ring.a ? ring : UI_BORDER;
    d2_circle(cx, cy, r + 2.5f, ui_fade(rc, a));
    d2_circle_grad(cx, cy, r, ui_fade(rgb(246, 248, 251), a), ui_fade(rgb(218, 226, 236), a));
    if (a > 0.85f && p) ui_portrait(p, face, cx - r, cy - r, r * 2, r * 2, app_time() + cx * 0.01f);
    d2_ring(cx, cy, r + 0.5f, 3, 0, TAU_F, ui_fade(rc, a));
}

// ---------------------------------------------------------------- confirm

void ui_confirm_open(UiConfirm* c, const char* title, const char* body, const char* yes, const char* no, bool danger) {
    c->open = true;
    c->t0 = app_time();
    c->title = title; c->body = body; c->yes = yes; c->no = no; c->alt = NULL; c->danger = danger;
    ui_nav_init(&c->nav, c->btn, 3, no ? 1 : 0, -1);
    c->btn[0].confirm = no != NULL;
    sfx_play(SFX_UI_TOGGLE, 0.6f, 1, 0);
}

// the way out on the left, the action on the right, one row inside the panel's padding
static void confirm_layout(UiConfirm* c, float* px, float* py, float* pw, float* ph) {
    int n = 1 + (c->no != NULL) + (c->alt != NULL), lines = c->body ? ui_wrap_count(c->body, 16, 420) : 0;
    float w = 480, h = 154 + lines * 22, pad = 30, gap = 20, sk = UI_BTN_H * 0.24f;
    *px = UI_W * 0.5f - w * 0.5f; *py = UI_H * 0.5f - h * 0.5f; *pw = w; *ph = h;
    float bw = n > 1 ? (w - 2 * pad - sk - gap * (n - 1)) / n : 200, by = *py + h - 26 - UI_BTN_H;
    float x = n > 1 ? *px + pad : *px + (w - sk - bw) * 0.5f;
    static const char* ids[3] = {"confirm.yes", "confirm.no", "confirm.alt"};
    const char* lab[3] = {c->yes, c->no, c->alt};
    static const int order[3] = {1, 2, 0};
    for (int k = 0; k < 3; k++) {
        int i = order[k];
        ui_btn(&c->btn[i], ids[i], lab[i] ? x : -1000, by, bw, UI_BTN_H, -10);
        c->btn[i].enabled = lab[i] != NULL;
        if (lab[i]) x += bw + gap;
    }
}

static int confirm_close(UiConfirm* c, int answer) {
    c->open = false;
    c->t1 = app_time();
    return answer;
}

int ui_confirm_update(UiConfirm* c) {
    if (!c->open) return -1;
    float px, py, pw, ph;
    confirm_layout(c, &px, &py, &pw, &ph);
    if (app_time() - c->t0 < 0.15f) return -1;
    if (ui_back_pressed(-1)) { sfx_play(SFX_UI_BACK, 0.6f, 1, 0); return confirm_close(c, c->no ? 0 : 1); }
    int k = ui_nav(&c->nav);
    return k < 0 ? -1 : confirm_close(c, k == 0 ? 1 : k == 1 ? 0 : 2);
}

void ui_confirm_draw(UiConfirm* c) {
    float t = app_time() - c->t0, gone = c->open ? 0 : saturate((app_time() - c->t1) / 0.14f);
    if (!c->title || gone >= 1) return;
    float px, py, pw, ph;
    confirm_layout(c, &px, &py, &pw, &ph);
    float a = saturate(t / 0.14f) * (1 - gone), e = ease_out_cubic(saturate(t / 0.22f)) * (1 - gone);
    d2_rect(0, 0, UI_W, UI_H, rgba(10, 16, 28, (u8)(150 * a)));
    float dy = (1 - e) * 12, y = py + dy;
    ui_panel(px, y, pw, ph, UI_R, a);
    d2_rect(px, y, 5, ph, ui_fade(c->danger ? UI_RED : UI_ACCENT, a));
    ui_display(c->title, px + 30, y + 40, ui_display_fit(c->title, 28, pw - 60), ALIGN_LEFT, ui_fade(UI_INK, a), NO_OUTLINE);
    if (c->body) ui_wrap(c->body, px + 30, y + 74, 16, pw - 60, 22, ALIGN_LEFT, ui_fade(UI_INK_SOFT, a), NO_OUTLINE);
    static const int order[3] = {1, 2, 0};
    const char* lab[3] = {c->yes, c->no, c->alt};
    for (int k = 0; k < 3; k++) {
        int i = order[k];
        if (!lab[i]) continue;
        UiBtn b = c->btn[i];
        b.y += dy;
        b.hide = 1 - a;
        ui_button(&b, lab[i], i ? UI_SECONDARY : c->danger && c->no ? UI_DANGER : UI_PRIMARY, -1, c->nav.focus == i);
    }
}

// ---------------------------------------------------------------- misc

void ui_music(MusicId id) {
    if (music_current() != id) music_play(id);
}

void ui_ambience(AmbienceId id) {
    static int cur = -100, cur_night = -1;
    int night = world_time() >= TIME_NIGHT;
    if ((int)id == cur && night == cur_night) return;
    cur = id;
    cur_night = night;
    audio_ambience(id, night);
}

void ui_whoosh(void) { sfx_play(SFX_UI_WHOOSH, 0.45f, 1, 0); }

void ui_set_time(TimeOfDay t) {
    if (world_time() != t) world_set_time_now(t);
}

bool ui_back_pressed(int pad) {
    for (int c = 0; c < MAX_PLAYERS; c++)
        if (g_pad[c].connected && (pad < 0 || pad == c) && (g_pad[c].down & (BTN_B | BTN_HOME))) return true;
    return false;
}
