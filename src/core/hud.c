#include "hud.h"
#include "draw2d.h"

#include <stdio.h>

static int s_count_last = -1;
static int s_tick_last = -1;

bool hud_countdown(float t) {
    if (t < 0) return false;
    int idx = (int)floorf(t);
    if (idx < s_count_last) s_count_last = -1;
    if (idx != s_count_last && idx <= 3) {
        s_count_last = idx;
        sfx_play(idx < 3 ? SFX_COUNT_BEEP : SFX_COUNT_GO, 0.9f, 1, 0);
    }
    if (t < 3.0f) {
        float f = t - idx;
        float s = 120 * (0.6f + 0.4f * ease_out_back(f * 2.2f)) * (1 + 0.15f * smoothstep(0.75f, 1, f));
        GXColor c = with_alpha(WHITE, 1 - smoothstep(0.8f, 1.0f, f));
        char buf[12];
        snprintf(buf, sizeof buf, "%d", 3 - idx);
        text_draw_shadowed(buf, UI_W * 0.5f, UI_H * 0.42f, s, ALIGN_CENTER, c, with_alpha(rgb(40, 60, 140), c.a / 255.0f));
    } else if (t < 4.0f) {
        float f = t - 3.0f;
        float s = 130 * (0.5f + 0.5f * ease_out_elastic(f * 1.8f));
        float a = 1 - smoothstep(0.6f, 1.0f, f);
        text_draw_shadowed("GO!", UI_W * 0.5f, UI_H * 0.42f, s, ALIGN_CENTER, with_alpha(rgb(255, 226, 70), a),
                           with_alpha(rgb(200, 60, 30), a));
    }
    return t >= 3.0f;
}

void hud_timer(float sec) {
    if (sec < 0) sec = 0;
    int whole = (int)ceilf(sec);
    bool hurry = sec <= 10.0f;
    if (hurry && whole != s_tick_last && whole <= 5 && whole > 0) sfx_play(SFX_TICK, 0.7f, 1, 0);
    s_tick_last = whole;
    float pulse = hurry ? 1 + 0.08f * (1 - (sec - floorf(sec))) : 1;
    float w = 132 * pulse, h = 46 * pulse, x = UI_W * 0.5f - w * 0.5f, y = 16;
    d2_shadow(x, y + 4, w, h, h * 0.5f, 10, rgba(0, 20, 60, 70));
    d2_rrect_grad(x, y, w, h, h * 0.5f, hurry ? rgb(255, 110, 90) : rgb(255, 255, 255), hurry ? rgb(220, 50, 50) : rgb(226, 232, 245));
    char buf[16];
    snprintf(buf, sizeof buf, "%d:%02d", whole / 60, whole % 60);
    text_draw(buf, UI_W * 0.5f + 12, y + h * 0.5f, 34 * pulse, ALIGN_CENTER, hurry ? WHITE : rgb(50, 60, 90), NO_OUTLINE);
    float cx = x + 26 * pulse, cy = y + h * 0.5f;
    d2_circle(cx, cy, 12 * pulse, hurry ? WHITE : rgb(50, 60, 90));
    d2_circle(cx, cy, 9 * pulse, hurry ? rgb(230, 70, 60) : WHITE);
    d2_line(cx, cy, cx, cy - 6 * pulse, 2.5f, hurry ? WHITE : rgb(50, 60, 90));
    d2_line(cx, cy, cx + 4 * pulse, cy, 2.5f, hurry ? WHITE : rgb(50, 60, 90));
}

void hud_scores(const MatchSetup* s, const char* const labels[MAX_PLAYERS], int lead_mask) {
    int n = s->count;
    float cw = 178, ch = 54, gap = 14;
    float total = n * cw + (n - 1) * gap;
    float x0 = UI_W * 0.5f - total * 0.5f, y = UI_H - ch - 18;
    for (int i = 0; i < n; i++) {
        float x = x0 + i * (cw + gap);
        d2_shadow(x, y + 4, cw, ch, 16, 10, rgba(0, 20, 60, 70));
        d2_rrect_grad(x, y, cw, ch, 16, PLAYER_COLORS[i], PLAYER_COLORS_DARK[i]);
        d2_rrect(x + 4, y + 4, cw - 8, ch * 0.42f, 12, rgba(255, 255, 255, 40));
        d2_circle(x + 27, y + ch * 0.5f, 19, WHITE);
        char tag[4];
        snprintf(tag, sizeof tag, s->human[i] ? "P%d" : "C", i + 1);
        text_draw(s->human[i] ? tag : "CPU", x + 27, y + ch * 0.5f, s->human[i] ? 17 : 13, ALIGN_CENTER, PLAYER_COLORS_DARK[i], NO_OUTLINE);
        text_draw(s->peb[i].name, x + 54, y + 17, 16, ALIGN_LEFT, rgba(255, 255, 255, 220), NO_OUTLINE);
        text_draw(labels[i] ? labels[i] : "", x + 54, y + 37, 26, ALIGN_LEFT, WHITE, with_alpha(PLAYER_COLORS_DARK[i], 0.9f));
        if (lead_mask & (1 << i)) {
            float cx = x + cw - 22, cy = y - 2;
            float pts[10] = {cx - 14, cy + 8, cx - 14, cy - 8, cx - 5, cy, cx + 5, cy, cx + 14, cy - 8};
            d2_rect(cx - 14, cy, 28, 9, rgb(255, 200, 40));
            d2_tri(pts[2], pts[3], cx - 14, cy + 1, cx - 3, cy + 1, rgb(255, 200, 40));
            d2_tri(cx, cy - 11, cx - 7, cy + 1, cx + 7, cy + 1, rgb(255, 200, 40));
            d2_tri(pts[8], pts[9], cx + 3, cy + 1, cx + 14, cy + 1, rgb(255, 200, 40));
            d2_circle(cx, cy - 11, 2.5f, rgb(255, 240, 150));
        }
    }
}

bool hud_banner(const char* text, float t, GXColor color) {
    if (t < 0 || t > 2.2f) return t <= 2.2f && t >= 0;
    float in = ease_out_back(t / 0.35f), out = smoothstep(1.7f, 2.2f, t);
    float h = 110 * in, y = UI_H * 0.42f;
    float slide = out * UI_W;
    d2_rect(-slide, y - h * 0.5f, UI_W, h, with_alpha(color, 0.92f));
    d2_rect(-slide, y - h * 0.5f, UI_W, 6, rgba(255, 255, 255, 120));
    d2_rect(-slide, y + h * 0.5f - 6, UI_W, 6, rgba(0, 0, 0, 50));
    float s = 86 * (0.7f + 0.3f * in);
    text_draw_shadowed(text, UI_W * 0.5f + slide, y, s, ALIGN_CENTER, WHITE, color_scale(color, 0.55f));
    return true;
}

void hud_popup(float x, float y, const char* text, GXColor color, float age) {
    if (age < 0 || age > 1.1f) return;
    float a = 1 - smoothstep(0.65f, 1.1f, age);
    float s = 30 * (0.6f + 0.4f * ease_out_back(age / 0.25f));
    text_draw(text, x, y - 46 * ease_out_cubic(age), s, ALIGN_CENTER, with_alpha(color, a), with_alpha(rgb(30, 30, 60), a));
}

void hud_player_tag(float x, float y, int slot, bool human, float alpha) {
    char buf[16];
    snprintf(buf, sizeof buf, human ? "P%d" : "CPU", slot + 1);
    float w = human ? 38 : 46, h = 22;
    d2_rrect(x - w * 0.5f, y - h, w, h, 9, with_alpha(PLAYER_COLORS[slot], alpha));
    d2_tri(x - 6, y - 1, x + 6, y - 1, x, y + 7, with_alpha(PLAYER_COLORS[slot], alpha));
    text_draw(buf, x, y - h * 0.5f, 15, ALIGN_CENTER, with_alpha(WHITE, alpha), NO_OUTLINE);
}

static int glyph_for(const char* tok) {
    static const char* names[] = {"[A]", "[B]", "[1]", "[2]", "[+]", "[-]", "[HOME]", "[DPAD]", "[PTR]", "[SHAKE]", "[TILT]"};
    for (int i = 0; i < ARRAY_LEN(names); i++)
        if (!strncmp(tok, names[i], strlen(names[i]))) return i;
    return -1;
}

void hud_hint(const char* line, float alpha) {
    if (!line || alpha <= 0) return;
    int g = -1;
    const char* txt = line;
    if (line[0] == '[') {
        g = glyph_for(line);
        const char* e = strchr(line, ']');
        if (e) txt = e + 1;
        while (*txt == ' ') txt++;
    }
    float tw = text_width(txt, 22) + (g >= 0 ? 34 : 0);
    float x = UI_W * 0.5f - tw * 0.5f - 14, y = UI_H - 44;
    d2_rrect(x, y, tw + 28, 34, 17, rgba(20, 30, 60, (u8)(150 * alpha)));
    if (g >= 0) d2_button_glyph(g, x + 28, y + 17, 24);
    text_draw(txt, x + 14 + (g >= 0 ? 34 : 0), y + 17, 22, ALIGN_LEFT, with_alpha(WHITE, alpha), NO_OUTLINE);
}
