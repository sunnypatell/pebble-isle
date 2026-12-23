// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "hud.h"
#include "audio.h"
#include "app.h"
#include "draw2d.h"
#include "labels.h"

#include <stdio.h>

// sports-broadcast styling: dark angled boxes, condensed italic numerals, one cyan
// accent, seat colors only where they identify someone. motion is quick ease-out.

static int s_count_last = -1;
static int s_tick_last = -1, s_tick_held;
static float s_tick_sec;

static const GXColor HUD_INK = {26, 32, 44, 255};
static const GXColor HUD_SOFT = {106, 114, 128, 255};
static const GXColor HUD_DARK = {20, 27, 40, 255};
static const GXColor HUD_ACCENT = {41, 182, 236, 255};
static const GXColor HUD_RED = {214, 52, 58, 255};
static const GXColor HUD_GOLD = {246, 186, 40, 255};
static const GXColor HUD_SHADOW = {0, 16, 40, 60};

void fmt_int(char* out, int n, int v) {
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

static GXColor fade(GXColor c, float a) { c.a = (u8)(c.a * saturate(a)); return c; }
static GXColor darker(GXColor c, float t) { return color_lerp(c, rgba(14, 18, 28, c.a), t); }
static GXColor lighter(GXColor c, float t) { return color_lerp(c, rgba(255, 255, 255, c.a), t); }

static void display(const char* s, float x, float y, float size, int align, GXColor fill, GXColor outline) {
    text_font(FONT_DISPLAY);
    text_draw(s, x, y, size, align, fill, outline);
    text_font(FONT_UI);
}

static float display_width(const char* s, float size) {
    text_font(FONT_DISPLAY);
    float w = text_width(s, size);
    text_font(FONT_UI);
    return w;
}

// digits in fixed cells so a ticking clock never jitters sideways
void hud_digits(const char* s, float x, float y, float size, int align, GXColor fill) {
    text_font(FONT_DISPLAY);
    float cell = text_width("0", size) * 1.04f, w = 0;
    for (const char* p = s; *p; p++) {
        char ch[2] = {*p, 0};
        w += (*p >= '0' && *p <= '9') ? cell : text_width(ch, size);
    }
    x -= w * 0.5f * align;
    for (; *s; s++) {
        char ch[2] = {*s, 0};
        float cw = (*s >= '0' && *s <= '9') ? cell : text_width(ch, size);
        text_draw(ch, x + cw * 0.5f, y, size, ALIGN_CENTER, fill, NO_OUTLINE);
        x += cw;
    }
    text_font(FONT_UI);
}

// the clock and the chips slide in when they join a picture; a wipe that hid them for a moment does not count
typedef struct { u32 seen; float t0; } Entry;
static Entry s_timer_in = {0, -10}, s_chips_in = {0, -10};
static float entry(Entry* e) {
    u32 now = gfx_frame_count();
    if (now - e->seen > 60) e->t0 = app_time();
    e->seen = now;
    return ease_out_cubic(saturate((app_time() - e->t0) / 0.25f));
}

void hud_reset(void) { s_count_last = s_tick_last = -1; }

bool hud_countdown(float t) {
    if (t < 0) return false;
    int idx = (int)floorf(t);
    if (idx < s_count_last) s_count_last = -1;
    if (idx != s_count_last && idx <= 3) {
        if (idx == 3) music_count_in(0);
        else if (s_count_last < 0) music_count_in(3.0f - t);
        s_count_last = idx;
        sfx_play(idx < 3 ? SFX_COUNT_BEEP : SFX_COUNT_GO, 0.9f, 1, 0);
    }
    float cx = UI_W * 0.5f, cy = UI_H * 0.42f;
    if (t < 3.0f) {
        float f = t - idx;
        // slam in, hold, fade
        float in = ease_out_cubic(saturate(f / 0.14f)), out = smoothstep(0.78f, 1.0f, f);
        float a = saturate(f / 0.06f) * (1 - out);
        float s = 150 * (1.35f - 0.35f * in) * (1 - 0.08f * out);
        float bw = 236 * in, bh = 128;
        d2_skew_rect(cx - bw * 0.5f - 15, cy - bh * 0.5f, bw, bh, 30, fade(rgba(20, 27, 40, 170), a));
        d2_skew_rect(cx + bw * 0.5f - 1, cy - bh * 0.5f, 10, bh, 30, fade(HUD_ACCENT, a));
        char buf[4];
        snprintf(buf, sizeof buf, "%d", (3 - idx) % 10);
        display(buf, cx + 4, cy + 4, s, ALIGN_CENTER, fade(rgba(0, 10, 30, 90), a), NO_OUTLINE);
        display(buf, cx, cy, s, ALIGN_CENTER, fade(WHITE, a), NO_OUTLINE);
    } else if (t < 4.0f) {
        float f = t - 3.0f;
        float a = 1 - smoothstep(0.55f, 1.0f, f);
        float in = ease_out_cubic(saturate(f / 0.16f));
        float bw = (UI_W + 60) * in, bh = 150;
        d2_skew_rect(cx - bw * 0.5f - 16, cy - bh * 0.5f, bw, bh, 32, fade(rgba(41, 182, 236, 210), a));
        d2_rect(cx - bw * 0.5f, cy - bh * 0.5f + 7, bw, 2, fade(rgba(255, 255, 255, 150), a));
        d2_rect(cx - bw * 0.5f, cy + bh * 0.5f - 9, bw, 2, fade(rgba(255, 255, 255, 150), a));
        float s = 170 * (1.25f - 0.25f * in);
        display("GO!", cx + 4, cy + 4, s, ALIGN_CENTER, fade(rgba(0, 40, 80, 90), a), NO_OUTLINE);
        display("GO!", cx, cy, s, ALIGN_CENTER, fade(WHITE, a), NO_OUTLINE);
    }
    return t >= 3.0f;
}

// the clock carries the last ten seconds: it turns red, kicks on every second, the music speeds up,
// a big number pops under it for the last five with a tick that climbs in pitch, and it shakes
// for the final three
static void timer(float sec, bool aside) {
    labels_roof(UI_W * 0.5f - 82, UI_W * 0.5f + 82, 70);
    if (sec < 0) sec = 0;
    int whole = (int)ceilf(sec);
    bool hurry = sec <= 10.0f && sec > 0;
    if (whole != s_tick_last) {
        if (hurry && whole == 10) { sfx_play(SFX_WHISTLE, 0.45f, 1.25f, 0); music_rush(true); }
        else if (hurry && whole <= 5) sfx_play(SFX_TICK, 0.55f + 0.08f * (5 - whole), 1.0f + 0.06f * (5 - whole), 0);
        else if (hurry) sfx_play(SFX_TICK, 0.3f, 0.9f, 0);
        else if (whole == 30 && s_tick_last > 30) music_set_layer(0.6f);
        if (whole > 10 && s_tick_last >= 0 && s_tick_last <= 10) music_rush(false);   // a new round reset the clock
        s_tick_last = whole;
    }
    // a clock that was stopped (a pause, a match decided early) settles instead of shaking on
    s_tick_held = sec == s_tick_sec ? s_tick_held + 1 : 0;
    s_tick_sec = sec;
    float live = 1 - saturate((s_tick_held - 2) / 10.0f);
    float frac = sec - floorf(sec);
    float beat = hurry ? saturate((frac - 0.84f) / 0.16f) * live : 0;
    float kick = 1 + (whole <= 5 && hurry ? 0.12f : 0.07f) * sinf(beat * PI_F);
    float now = app_time();
    float shake = hurry && whole <= 3 ? 2.2f * (1 - frac) * live : 0;
    float sx = shake * sinf(now * 71.0f), sy = shake * 0.6f * sinf(now * 53.0f + 1.3f);
    float in = entry(&s_timer_in);
    float w = 140 * kick, h = 48 * kick, x = UI_W * 0.5f - w * 0.5f + sx, y = 18 - (kick - 1) * 14 + sy - (1 - in) * 80;
    bool was = d2_safe_exempt(true);
    d2_safe_exempt(was || in < 1);
    // the red flashes brighter on each new second
    GXColor box = hurry ? color_lerp(HUD_RED, rgb(255, 104, 92), (1 - saturate((1 - frac) * 4)) * live) : HUD_DARK;
    d2_skew_shadow(x, y + 4, w + 5, h, 12, 0, 12, HUD_SHADOW);
    d2_skew_rect_grad(x, y, w, h, 12, lighter(box, 0.1f), box);
    d2_skew_rect(x + w - 2, y, 7, h, 12, hurry ? WHITE : HUD_ACCENT);
    char buf[16];
    snprintf(buf, sizeof buf, "%d:%02d", (whole / 60) % 100, whole % 60);
    hud_digits(buf, x + w * 0.5f + 16 * kick, y + h * 0.5f + 1, 36 * kick, ALIGN_CENTER, WHITE);
    float cx = x + 30 * kick, cy = y + h * 0.5f + 1, r = 10 * kick;
    GXColor ic = hurry ? WHITE : HUD_ACCENT;
    d2_rect(cx - 2, cy - r - 4.5f, 4, 3.5f, ic);
    d2_ring(cx, cy, r - 1, 2.2f, 0, TAU_F, ic);
    float ha = -frac * TAU_F;
    d2_line(cx, cy, cx + sinf(ha) * (r - 4), cy - cosf(ha) * (r - 4), 2, ic);
    if (hurry && whole <= 5) {
        // the big number pops in on the second and fades while the next one comes
        float age = 1 - frac, pop = ease_out_back(saturate(age / 0.18f)), fadeo = (1 - smoothstep(0.55f, 0.95f, age)) * live;
        char n[4];
        snprintf(n, sizeof n, "%d", whole);
        float nx = UI_W * 0.5f - (aside ? 105 : 0), ny = aside ? 56 : y + h + 56, ds = (aside ? 56 : 78) * (0.7f + 0.3f * pop);
        hud_digits(n, nx + 3, ny + 3, ds, ALIGN_CENTER, rgba(0, 10, 30, (u8)((aside ? 190 : 90) * fadeo)));
        hud_digits(n, nx, ny, ds, ALIGN_CENTER, fade(whole <= 3 ? rgb(255, 96, 86) : WHITE, 0.92f * fadeo));
    }
    d2_safe_exempt(was);
}

void hud_timer(float sec) { timer(sec, false); }
void hud_timer_aside(float sec) { timer(sec, true); }

// per-slot label kick + leader state
static char s_label_last[MAX_PLAYERS][24];
static float s_label_t[MAX_PLAYERS];
static int s_lead_last;
static float s_lead_cue = -10;
static float s_lead_t[MAX_PLAYERS];

static void crown(float cx, float cy, float s, GXColor c) {
    float base[8] = {cx - s, cy + s * 0.45f, cx + s, cy + s * 0.45f, cx + s * 0.92f, cy, cx - s * 0.92f, cy};
    d2_poly(base, 4, c);
    d2_tri(cx - s, cy + s * 0.05f, cx - s * 0.95f, cy - s * 0.6f, cx - s * 0.35f, cy + s * 0.05f, c);
    d2_tri(cx - s * 0.42f, cy + s * 0.05f, cx, cy - s * 0.8f, cx + s * 0.42f, cy + s * 0.05f, c);
    d2_tri(cx + s * 0.35f, cy + s * 0.05f, cx + s * 0.95f, cy - s * 0.6f, cx + s, cy + s * 0.05f, c);
}

void hud_scores(const MatchSetup* s, const char* const labels[MAX_PLAYERS], int lead_mask) {
    int n = clampi(s->count, 1, MAX_PLAYERS);
    float gap = 12, ch = HUD_CHIPS_H;
    float cw = minf(184, (UI_W - 2 * UI_SAFE_X - gap * (n - 1)) / n);
    float total = n * cw + (n - 1) * gap;
    float in = entry(&s_chips_in);
    float x0 = UI_W * 0.5f - total * 0.5f, y = HUD_CHIPS_TOP + (1 - in) * (UI_H - HUD_CHIPS_TOP + 12);
    float now = app_time();
    for (int i = 0; i < n; i++) {
        const char* lab = labels[i] ? labels[i] : "";
        if (strncmp(lab, s_label_last[i], sizeof s_label_last[i] - 1)) {
            if (s_label_last[i][0]) s_label_t[i] = now;
            snprintf(s_label_last[i], sizeof s_label_last[i], "%s", lab);
        }
        if ((lead_mask & (1 << i)) && !(s_lead_last & (1 << i))) s_lead_t[i] = now;
    }
    // a new leader gets a short cue; a tie that adds a crown or the first leader of a match does not
    int gained = lead_mask & ~s_lead_last;
    if (gained && s_lead_last && !(lead_mask & s_lead_last) && now - s_lead_cue > 0.8f) {
        sfx_play(SFX_UI_TOAST, 0.3f, 1.12f, 0);
        s_lead_cue = now;
    }
    s_lead_last = lead_mask;

    // slanted seat tab and score panel. one size for all names and one for all scores
    const float sk = 9, tw = cw < 160 ? 36 : 43, room = cw - tw - 19;
    float ns = 13, base = 28;
    for (int i = 0; i < n; i++) {
        float nw = text_width(s->peb[i].name, ns), lw = labels[i] ? display_width(labels[i], base) : 0;
        if (nw > room) ns *= room / nw;
        if (lw > room) base *= room / lw;
    }
    bool was = d2_safe_exempt(true);
    d2_safe_exempt(was || in < 1);
    for (int i = 0; i < n; i++) d2_skew_shadow(x0 + i * (cw + gap), y + 4, cw - sk, ch, sk, 0, 12, HUD_SHADOW);
    for (int i = 0; i < n; i++) {
        float x = x0 + i * (cw + gap);
        GXColor c = PLAYER_COLORS[i];
        bool lead = lead_mask & (1 << i);
        d2_skew_rect_grad(x + tw - 4, y, cw - sk - tw + 4, ch, sk, WHITE, rgb(238, 241, 245));
        if (lead) d2_skew_rect(x + tw + sk * (1 - 3 / ch), y, cw - sk - tw, 3, sk * 3 / ch, HUD_GOLD);
        d2_skew_rect_grad(x, y, tw, ch, sk, lighter(c, 0.08f), darker(c, 0.12f));
        char tag[8];
        snprintf(tag, sizeof tag, "P%d", (i + 1) % 10);
        display(s->human[i] ? tag : "CPU", x + (tw + sk) * 0.5f, y + ch * 0.5f + 1, s->human[i] ? 24 : 17, ALIGN_CENTER, ink_on(c), NO_OUTLINE);
        float tx = x + tw + 9;
        text_draw(s->peb[i].name, tx + 3.5f, y + 14, ns, ALIGN_LEFT, HUD_SOFT, NO_OUTLINE);
        float pt = now - s_label_t[i];
        float k = pt < 0.22f ? 1 + 0.14f * sinf(saturate(pt / 0.22f) * PI_F) : 1;
        const char* lab = labels[i] ? labels[i] : "";
        float ls = base * k, lw = display_width(lab, ls);
        if (lw > room + 4) ls *= (room + 4) / lw;
        display(lab, tx, y + 33, ls, ALIGN_LEFT, HUD_INK, NO_OUTLINE);
        if (lead) {
            float e = ease_out_cubic(saturate((now - s_lead_t[i]) / 0.25f));
            // seated on the chip's top edge
            float cyy = y - 3.6f + (1 - e) * 6;
            crown(x + cw - 14, cyy + 1.2f, 8 * e, rgba(120, 80, 0, 90));
            crown(x + cw - 14, cyy, 8 * e, HUD_GOLD);
        }
    }
    d2_safe_exempt(was);
}

bool hud_banner(const char* text, float t, GXColor color) {
    if (t < 0 || t > 2.2f) return false;
    float in = ease_out_cubic(saturate(t / 0.24f)), out = ease_in_cubic(saturate((t - 1.75f) / 0.4f));
    float y = UI_H * 0.42f, h = 112;
    float x = (1 - in) * -UI_W * 1.1f + out * UI_W * 1.1f;
    d2_safe_exempt(in < 0.999f || out > 0.001f);   // sliding in or out across the edge is the point
    d2_skew_shadow(x - 40, y - h * 0.5f + 6, UI_W + 80, h, 24, 0, 24, HUD_SHADOW);
    d2_skew_rect_grad(x - 40, y - h * 0.5f, UI_W + 80, h, 24, lighter(color, 0.06f), darker(color, 0.2f));
    d2_rect(x - 40, y - h * 0.5f + 7, UI_W + 80, 2, rgba(255, 255, 255, 140));
    d2_rect(x - 40, y + h * 0.5f - 9, UI_W + 80, 2, rgba(255, 255, 255, 140));
    float tx = UI_W * 0.5f + (1 - in) * -UI_W * 1.1f + out * UI_W * 1.4f;
    // long names on a 4:3 set: shrink to fit the title-safe width rather than run off it
    float s = 96, room = UI_W - 2 * UI_SAFE_X - 24, w = display_width(text, s);
    if (w > room) s *= room / w;
    display(text, tx + 4, y + 4, s, ALIGN_CENTER, rgba(0, 10, 30, 100), NO_OUTLINE);
    display(text, tx, y, s, ALIGN_CENTER, WHITE, NO_OUTLINE);
    d2_safe_exempt(false);
    return true;
}

void hud_popup(float x, float y, const char* text, GXColor color, float age) {
    if (age < 0 || age > 1.1f) return;
    float a = 1 - smoothstep(0.7f, 1.1f, age);
    float s = 34 * (1.25f - 0.25f * ease_out_cubic(saturate(age / 0.15f)));
    float yy = y - 44 * ease_out_cubic(saturate(age / 0.9f));
    display(text, x, yy, s, ALIGN_CENTER, fade(color, a), fade(darker(color, 0.65f), a));
}

// ---------------------------------------------------------------- glyph text

static int glyph_for(const char* tok, int* len) {
    static const char* names[] = {"[A]", "[B]", "[1]", "[2]", "[+]", "[-]", "[HOME]", "[DPAD]", "[PTR]", "[SHAKE]", "[TILT]"};
    for (int i = 0; i < ARRAY_LEN(names); i++) {
        int l = strlen(names[i]);
        if (!strncmp(tok, names[i], l)) { *len = l; return i; }
    }
    return -1;
}

// walks a line, drawing each text run or glyph. returns the total width
static float glyph_walk(const char* line, float size, float x, float y, GXColor fill, GXColor outline, bool draw) {
    float pen = 0, gs = size * 1.18f, gadv = size * 1.32f;
    char run[160];
    int rl = 0;
    const char* p = line;
    while (1) {
        int tl = 0, g = (*p == '[') ? glyph_for(p, &tl) : -1;
        if (g >= 0 || !*p) {
            if (rl) {
                run[rl] = 0;
                if (draw) text_draw(run, x + pen, y, size, ALIGN_LEFT, fill, outline);
                pen += text_width(run, size);
                rl = 0;
            }
            if (!*p) break;
            // light text means a dark backing. only the line glyphs need the light strokes: the
            // _ex variant also whitens the letter on the light button faces (a, b, 1, 2, +, -)
            bool line = g == BTN_GLYPH_DPAD || g == BTN_GLYPH_POINTER || g == BTN_GLYPH_SHAKE || g == BTN_GLYPH_TILT;
            if (draw) {
                // the icons fade with the words around them
                float was = d2_glyph_alpha(fill.a / 255.0f);
                d2_button_glyph_ex(g, x + pen + gadv * 0.5f, y, gs, line && fill.r + fill.g + fill.b > 480);
                d2_glyph_alpha(was);
            }
            pen += gadv;
            p += tl;
            if (*p == ' ') { p++; pen += size * 0.22f; }
            continue;
        }
        if (rl < (int)sizeof run - 1) run[rl++] = *p;
        p++;
    }
    return pen;
}

float hud_glyph_text_width(const char* line, float size) {
    return line ? glyph_walk(line, size, 0, 0, WHITE, NO_OUTLINE, false) : 0;
}

void hud_glyph_text(const char* line, float x, float y, float size, int align, GXColor fill, GXColor outline) {
    if (!line || !*line) return;
    float w = hud_glyph_text_width(line, size);
    glyph_walk(line, size, x - w * 0.5f * align, y, fill, outline, true);
}

#define HINT_H 36.0f
void hud_hint_at(const char* line, float alpha, float y) {
    if (!line || alpha <= 0) return;
    float s = 18, room = UI_W - 2 * UI_SAFE_X - 54;
    float tw = hud_glyph_text_width(line, s);
    if (tw > room) { s *= room / tw; tw = room; }
    float h = HINT_H, w = tw + 44, x = UI_W * 0.5f - w * 0.5f;
    d2_skew_shadow(x - 9, y + 3, w + 9, h, 8, 0, 10, rgba(0, 16, 40, (u8)(64 * alpha)));
    d2_skew_rect(x, y, w, h, 8, rgba(255, 255, 255, (u8)(240 * alpha)));
    d2_skew_rect(x - 9, y, 6, h, 8, fade(HUD_ACCENT, alpha));
    hud_glyph_text(line, x + 22, y + h * 0.5f, s, ALIGN_LEFT, fade(HUD_INK, alpha), NO_OUTLINE);
}

// just above the score chips, inside the title-safe area
void hud_hint(const char* line, float alpha) { hud_hint_at(line, alpha, HUD_CHIPS_TOP - HINT_H - 10); }
