// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// hud: broadcast-style race graphics per view (position, lap, time, rings, boost, map) and globals
#include "glide_int.h"
#include "../../core/draw2d.h"
#include "../../core/hud.h"
#include "../../core/labels.h"

#include <stdio.h>

static const GXColor PANEL0 = {14, 20, 34, 214};
static const GXColor PANEL1 = {28, 38, 58, 214};
static const GXColor LIGHT = {246, 248, 251, 236};
static const GXColor INK = {30, 36, 50, 255};
static const GXColor MUTED = {150, 164, 186, 255};      // on the dark panels
static const GXColor CAPTION = {104, 116, 138, 255};    // on the light ones
static const GXColor ACCENT = {41, 182, 236, 255};
static const GXColor GOLDC = {255, 202, 72, 255};

const char* gl_ordinal(int p) {
    static const char* s[] = {"TH", "ST", "ND", "RD", "TH"};
    return s[p >= 1 && p <= 3 ? p : 4];
}

int gl_centis(float t) { return t > 0 ? (int)(t * 100.0f + 0.5f) : 0; }

void gl_format_time(char* buf, int n, float t) {
    int cs = gl_centis(t);
    snprintf(buf, n, "%d:%02d.%02d", cs / 6000, (cs / 100) % 60, cs % 100);
}

static GXColor place_color(int p) {
    switch (p) {
        case 1: return GOLDC;
        case 2: return rgb(206, 216, 230);
        case 3: return rgb(226, 150, 96);
        default: return rgb(170, 186, 206);
    }
}

// a view's title-safe rect: tvs crop the screen edge, while split seams stay visible
static void safe_rect(const GlView* v, float k, float* l, float* t, float* r, float* b) {
    float pad = 10 * k;
    *l = maxf(v->x + pad, UI_SAFE_X);
    *t = maxf(v->y + pad, UI_SAFE_Y);
    *r = minf(v->x + v->w - pad, UI_W - UI_SAFE_X);
    *b = minf(v->y + v->h - pad, UI_H - UI_SAFE_Y);
    // quadrants share a map at the screen center and a clock above it; keep the corner blocks clear
    if (g.nviews >= 3) {
        if (v->x < UI_W * 0.5f) *r = minf(*r, UI_W * 0.5f - 84);
        else *l = maxf(*l, UI_W * 0.5f + 84);
    }
}

static void scissor(float x, float y, float w, float h) {
    float sx = g_rmode->fbWidth / UI_W, sy = g_rmode->efbHeight / UI_H;
    GX_SetScissor((u32)(x * sx), (u32)(y * sy), (u32)(w * sx + 0.5f), (u32)(h * sy + 0.5f));
}
static void scissor_full(void) { GX_SetScissor(0, 0, g_rmode->fbWidth, g_rmode->efbHeight); }

// split screen multiplies every 2d primitive by the view count, so extras drop out there
static bool lite(void) { return g.nviews > 1; }

// captions shrink with their view only down to what a tv can still show
static float cap(float size, float k) { return maxf(size * k, 11.0f); }

typedef struct { float x, y, w, h; } Box;
static Box s_keep[6];      // panels this view's name tags must not slide under
static int s_nkeep;
static void keep_clear(float x, float y, float w, float h) { s_keep[s_nkeep++] = (Box){x, y, w, h}; }

// 0 where a tag with its foot at (x, y) would touch a panel, rising to 1 a few pixels away
static float tag_room(float x, float y) {
    float room = 1;
    for (int i = 0; i < s_nkeep; i++) {
        const Box* b = &s_keep[i];
        float dx = maxf(b->x - (x + 34), (x - 34) - (b->x + b->w)), dy = maxf(b->y - y, (y - 34) - (b->y + b->h));
        room = minf(room, saturate(maxf(dx, dy) / 10.0f));
    }
    return room;
}

static void panel(float x, float y, float w, float h, float skew, float a) {
    if (!lite()) d2_skew_shadow(x, y + 3, w, h, skew, 0, 8, rgba(0, 10, 30, (u8)(60 * a)));
    d2_skew_rect_grad(x, y, w, h, skew, with_alpha(PANEL1, a * PANEL1.a / 255.0f), with_alpha(PANEL0, a * PANEL0.a / 255.0f));
}

static void chevron(float cx, float cy, float ang, float s, GXColor c) {
    float ca = cosf(ang), sa = sinf(ang);
    float pts[4][2] = {{0.9f, 0}, {-0.5f, 0.75f}, {-0.15f, 0}, {-0.5f, -0.75f}};
    float xy[8];
    for (int i = 0; i < 4; i++) {
        xy[i * 2] = cx + (pts[i][0] * ca - pts[i][1] * sa) * s;
        xy[i * 2 + 1] = cy + (pts[i][0] * sa + pts[i][1] * ca) * s;
    }
    // concave arrowhead as two triangles
    d2_tri(xy[0], xy[1], xy[2], xy[3], xy[4], xy[5], c);
    d2_tri(xy[0], xy[1], xy[4], xy[5], xy[6], xy[7], c);
}

// a streak that starts at its full width and runs out to a point
static void spike(float x0, float y0, float x1, float y1, float w, GXColor c) {
    float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
    if (l < 1) return;
    float nx = -dy / l * w * 0.5f, ny = dx / l * w * 0.5f;
    d2_tri(x0 + nx, y0 + ny, x0 - nx, y0 - ny, x1, y1, c);
}

static void speed_lines(const GlView* v, float k) {
    const GlRacer* r = &g.r[v->racer];
    float inten = saturate((r->speed - 26.0f) / 10.0f) * 0.6f + r->boost_vis * 0.55f + r->draft * 0.25f;
    if (inten < 0.03f) return;
    inten = minf(inten, 1.0f);
    float cx = v->x + v->w * 0.5f, cy = v->y + v->h * 0.47f;
    float R = sqrtf(v->w * v->w + v->h * v->h) * 0.5f;
    for (int j = 0; j < 24; j++) {
        float h = fmodf(j * 0.6180339f, 1.0f);
        float a = j * 2.39996f;
        float p = fmodf(g.t * (1.8f + h * 1.4f) + h * 7.0f, 1.0f);
        float r0 = R * (0.55f + 0.45f * p), len = R * 0.13f * (0.5f + p);
        float ca = cosf(a), sa = sinf(a);
        spike(cx + ca * (r0 + len), cy + sa * (r0 + len) * 0.85f, cx + ca * r0, cy + sa * r0 * 0.85f, 3.0f * k,
              rgba(255, 255, 255, (u8)(inten * sinf(PI_F * p) * 110)));
    }
}

// ring pass: a short burst of streaks rushing from the screen edge toward the vanishing point
static void pass_streaks(const GlView* v, float k) {
    const GlRacer* r = &g.r[v->racer];
    if (r->last_ring < 0 || r->pass_t >= 0.3f) return;
    float p = r->pass_t / 0.3f;
    float cx = v->x + v->w * 0.5f, cy = v->y + v->h * 0.47f;
    float R = sqrtf(v->w * v->w + v->h * v->h) * 0.5f;
    int n = lite() ? 9 : 18;
    GXColor c = r->pass_perfect ? rgb(255, 232, 160) : WHITE;
    for (int j = 0; j < n; j++) {
        float h = fmodf(j * 0.6180339f, 1.0f), a = TAU_F * (j + 0.7f * h) / n;
        float r1 = R * (1.0f - 0.5f * ease_out_cubic(p) - 0.12f * h), len = R * (0.18f + 0.1f * h) * (1.0f - p);
        float ca = cosf(a), sa = sinf(a);
        spike(cx + ca * r1, cy + sa * r1 * 0.85f, cx + ca * (r1 - len), cy + sa * (r1 - len) * 0.85f, 4.5f * k, with_alpha(c, 0.55f * (1.0f - p)));
    }
}

static void minimap(const GlView* v, float x, float y, float s, float k) {
    const GlRacer* me = &g.r[v->racer >= 0 ? v->racer : g.order[0]];
    if (lite()) {
        d2_rect(x, y, s, s, rgba(14, 22, 38, 150));
        if (gC.map_ok) d2_image(&gC.map_tex, x + 3 * k, y + 3 * k, s - 6 * k, s - 6 * k, rgba(255, 255, 255, 235));
    } else {
        d2_shadow(x, y + 3, s, s, 6 * k, 10, rgba(0, 10, 30, 60));
        d2_rrect(x, y, s, s, 6 * k, rgba(14, 22, 38, 150));
        if (gC.map_ok) d2_image(&gC.map_tex, x + 4 * k, y + 4 * k, s - 8 * k, s - 8 * k, rgba(255, 255, 255, 235));
        d2_rrect_outline(x, y, s, s, 6 * k, 1.2f, rgba(255, 255, 255, 70));
    }
    float in = s - 8 * k, sc = in / gC.map_size, ox = x + 4 * k, oy = y + 4 * k;
#define MX(p) (ox + ((p).x - gC.map_x0) * sc)
#define MY(p) (oy + ((p).z - gC.map_z0) * sc)
    for (int i = 0; i < gC.nstar; i++) {
        if (gC.star[i].respawn > 0 || (gl_star_hunt() && (g.r[0].star_mask >> i) & 1)) continue;
        float sx = MX(gC.star[i].pos), sy = MY(gC.star[i].pos), sr = (gl_star_hunt() ? 5.0f : 3.6f) * k;
        d2_star(sx, sy, sr * 1.35f, 0, rgba(12, 22, 40, 200));
        d2_star(sx, sy, sr, 0, rgb(255, 224, 120));
    }
    if (!me->finished && v->racer >= 0) {
        const GlRing* q = &gC.ring[me->next_ring];
        float p = 0.5f + 0.5f * sinf(g.t * 6.0f);
        d2_circle(MX(q->pos), MY(q->pos), (4.2f + 1.5f * p) * k, with_alpha(GOLDC, 0.5f));
        d2_circle(MX(q->pos), MY(q->pos), 3.0f * k, GOLDC);
    }
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < g.n; i++) {
            if ((i == v->racer) != (pass == 1)) continue;
            const GlRacer* r = &g.r[i];
            float px = MX(r->pos), py = MY(r->pos);
            if (i == v->racer) {
                float a = atan2f(cosf(r->yaw), sinf(r->yaw)), s2 = 6.5f * k;
                float tri[6] = {px + cosf(a) * s2, py + sinf(a) * s2, px + cosf(a + 2.5f) * s2 * 0.8f, py + sinf(a + 2.5f) * s2 * 0.8f,
                                px + cosf(a - 2.5f) * s2 * 0.8f, py + sinf(a - 2.5f) * s2 * 0.8f};
                float out[6];
                for (int q = 0; q < 3; q++) { out[q * 2] = px + (tri[q * 2] - px) * 1.35f; out[q * 2 + 1] = py + (tri[q * 2 + 1] - py) * 1.35f; }
                d2_poly(out, 3, WHITE);
                d2_poly(tri, 3, PLAYER_COLORS[i]);
            } else {
                d2_circle(px, py, 4.2f * k, rgba(255, 255, 255, 230));
                d2_circle(px, py, 3.0f * k, PLAYER_COLORS[i]);
            }
        }
#undef MX
#undef MY
}

static float gauge_h(float k) { return 32 * k + cap(13, k) * 0.75f; }

// one plate from the bottom left corner (x, y1): what feeds the boost, how much there is, and its button
static void boost_gauge(const GlView* v, float x, float y1, float k) {
    const GlRacer* r = &g.r[v->racer];
    bool locked = g.no_boost, button = v->human && !locked;
    float seg = 40 * k, bh = 12 * k, gap = 5 * k, bw = 4 * seg + 3 * gap, lean = 0.28f;
    float h = gauge_h(k), y = y1 - h, bx = x + 12 * k, by = y1 - 8 * k - bh, skew = bh * lean;
    panel(x, y, bw + (button ? 47 : 21) * k, h, h * lean, 1.0f);
    // the tow fills the boost, so its name takes the label's place while it lasts
    float tow = saturate((r->draft - 0.25f) * 3.0f), s = cap(13, k), ly = y + 7 * k + s * 0.375f, lx = bx + 5 * k;
    text_font(FONT_UI);
    if (tow < 0.5f) text_draw(locked ? "BOOST OFF" : "BOOST", lx, ly, s, ALIGN_LEFT, with_alpha(WHITE, 1.0f - 2.0f * tow), NO_OUTLINE);
    else text_draw("SLIPSTREAM", lx, ly, s, ALIGN_LEFT, with_alpha(rgb(150, 222, 255), 2.0f * tow - 1.0f), NO_OUTLINE);
    if (button) d2_button_glyph(BTN_GLYPH_A, bx + bw + 21 * k, y + h * 0.5f, 22 * k);
    float f = locked ? 0 : saturate(r->boost_meter) * 4.0f;
    bool full = !locked && r->boost_meter > 0.995f;
    float pulse = full ? 0.5f + 0.5f * sinf(g.t * 6.0f) : 0;
    GXColor top = r->boosting ? WHITE : color_lerp(rgb(120, 220, 255), WHITE, 0.3f * pulse);
    GXColor bot = r->boosting ? rgb(190, 236, 255) : ACCENT;
    if (g.nviews > 2) {
        // quadrants: one continuous bar keeps the 2d cost down
        d2_skew_rect(bx, by, bw, bh, skew, rgba(255, 255, 255, 46));
        if (f > 0.01f) d2_skew_rect_grad(bx, by, bw * f * 0.25f, bh, skew, top, bot);
        return;
    }
    for (int i = 0; i < 4; i++) {
        float sx = bx + i * (seg + gap);
        d2_skew_rect(sx, by, seg, bh, skew, rgba(255, 255, 255, 46));
        float fill = saturate(f - i);
        if (fill > 0.01f) d2_skew_rect_grad(sx, by, seg * fill, bh, skew * fill, top, bot);
    }
}

static void pops(const GlView* v, float k) {
    const GlRacer* r = &g.r[v->racer];
    // a quarter of a 4:3 screen has no room between the place and the clock: go below them
    float cx = v->x + v->w * 0.5f, base = v->y + v->h * (v->w < 340 ? 0.4f : 0.24f);
    int shown = 0;
    text_font(FONT_DISPLAY);
    for (int i = 0; i < GL_POPS; i++) {
        const GlPop* p = &r->pop[i];
        if (p->age > 1.3f) continue;
        float in = ease_out_cubic(p->age / 0.18f);
        float a = in * (1.0f - smoothstep(0.95f, 1.3f, p->age)) * (g.phase == PH_END && g.nviews > 1 ? 1.0f - saturate(g.end_t * 5) : 1.0f);
        float s = 30 * k * p->size;
        float y = base + shown * 36 * k - 8 * k * ease_out_cubic(p->age);
        float w = text_width(p->text, s) + 34 * k;
        d2_skew_rect(cx - w * 0.5f - 6 * k, y - s * 0.55f, w, s * 1.1f, 10 * k, rgba(12, 18, 32, (u8)(205 * a)));
        d2_skew_rect(cx - w * 0.5f - 6 * k, y - s * 0.55f, 4 * k, s * 1.1f, 10 * k, with_alpha(p->color, a));
        text_draw(p->text, cx + (1 - in) * 14 * k, y, s, ALIGN_CENTER, with_alpha(p->color, a), NO_OUTLINE);
        shown++;
    }
    text_font(FONT_UI);
}

static void reticle(const GlView* v, float k) {
    const GlRacer* r = &g.r[v->racer];
    float cx = v->x + v->w * 0.5f, cy = v->y + v->h * 0.5f;
    float px = cx + r->ctl.sx * 0.25f * v->w, py = cy - r->ctl.sy * 0.29f * v->h;
    if (!lite()) d2_ring(cx, cy, 16 * k, 1.5f * k, 0, TAU_F, rgba(255, 255, 255, 70));
    d2_circle(px, py, 6.5f * k, rgba(255, 255, 255, 210));
    d2_circle(px, py, 4.5f * k, PLAYER_COLORS[v->racer]);
    if (r->braking) d2_ring(px, py, 11 * k, 2 * k, 0, TAU_F, rgba(255, 150, 120, 200));
}

void gl_hud_view(int vi) {
    GlView* v = &g.view[vi];
    const GlRacer* r = &g.r[v->racer];
    float k = v->k;
    float sl, st, sr, sb;
    safe_rect(v, k, &sl, &st, &sr, &sb);
    scissor(v->x, v->y, v->w, v->h);
    text_font(FONT_UI);
    if (g.phase != PH_INTRO && !lite()) speed_lines(v, k);
    if (g.phase == PH_RACE) pass_streaks(v, k);

    // rival name tags, kept apart by the shared label stacker and clear of every panel
    s_nkeep = 0;
    if (g.n > 1) keep_clear(sl, st, 124 * k, 58 * k);
    keep_clear(sl, st, 120 * k, (g.n > 1 ? 88 : 24) * k);
    keep_clear(sr - 152 * k, st, 152 * k, (g.nviews > 2 ? 40 : gl_star_hunt() ? 152 : g.stage >= 0 ? 122 : r->perfect_chain >= 2 ? 96 : 70) * k);
    if (g.nviews <= 2) keep_clear(sr - 118 * k, sb - 118 * k, 118 * k, 118 * k);
    keep_clear(sl, sb - gauge_h(k), 234 * k, gauge_h(k));
    float ct = g.t - COUNT_FROM;
    if (ct < 4.0f) keep_clear(UI_W * 0.5f - 140, UI_H * 0.42f - 56, 280, 112);
    labels_begin();
    for (int i = 0; i < g.n; i++)
        if (v->tag_on[i]) {
            float d = v3_dist(g.r[i].pos, v->camera.eye);
            float x = v->tag_x[i], y = v->tag_y[i];
            // gone before its glider is: quarter views draw them to 80
            float a = (1.0f - (g.nviews > 2 ? smoothstep(50.0f, 78.0f, d) : smoothstep(60.0f, 120.0f, d))) * tag_room(x, y);
            a *= smoothstep(4.0f, 6.5f, d);  // a glider that thins out beside the camera takes its name along
            // tags sit and stack above their anchor
            if (x < v->x + 36 || x > v->x + v->w - 36 || y < v->y + 34 || y > sb) a = 0;
            // the spectator's standings column owns the left edge
            if (g.nhumans == 0 && x < UI_SAFE_X + 196 * 0.85f + 36 && y > 136 && y < 150 + g.n * 26 + 20) a = 0;
            if (a > 0.02f) labels_add(vi * MAX_PLAYERS + i, x, y, g.peb[i].name, with_alpha(PLAYER_COLORS_DARK[i], 0.9f), WHITE, g.setup.human[i] ? 2 : 1, a);
        }
    labels_draw();

    bool racing = g.phase == PH_RACE && !r->finished && !r->dnf;
    if (v->human && racing && !r->autopilot) reticle(v, k);
    if (r->autopilot && !r->finished) {
        char msg[48];
        snprintf(msg, sizeof msg, "P%d disconnected. CPU is covering.", v->racer + 1);
        float w = text_width(msg, 16 * k) + 30 * k, cx = v->x + v->w * 0.5f, y = v->y + v->h * 0.4f;
        d2_skew_rect(cx - w * 0.5f, y - 14 * k, w, 28 * k, 9 * k, rgba(14, 20, 34, 220));
        d2_skew_rect(cx - w * 0.5f, y - 14 * k, 5 * k, 28 * k, 9 * k, rgb(255, 170, 60));
        text_draw(msg, cx + 4 * k, y, 16 * k, ALIGN_CENTER, WHITE, NO_OUTLINE);
    }

    // next ring guidance
    if (racing) {
        float cx = v->x + v->w * 0.5f, cy = v->y + v->h * 0.5f;
        float m = 18 * k, hx = minf(cx - sl, sr - cx) - m, hy = minf(cy - st, sb - cy) - m;
        bool off = !v->ring_on || fabsf(v->ring_x - cx) > hx || fabsf(v->ring_y - cy) > hy;
        float ang = atan2f(v->ring_y - cy, v->ring_x - cx);
        bool turn = r->wrong_t > 1.0f;
        if (turn) {
            float fl = 0.5f + 0.5f * sinf(g.t * 8.0f);
            const char* msg = "WRONG WAY";
            text_font(FONT_DISPLAY);
            float w = text_width(msg, 30 * k) + 40 * k, by = v->y + v->h * 0.68f;
            d2_skew_rect(cx - w * 0.5f, by - 18 * k, w, 36 * k, 12 * k, rgba(214, 52, 44, (u8)(200 + 40 * fl)));
            text_draw(msg, cx + 6 * k, by, 30 * k, ALIGN_CENTER, WHITE, NO_OUTLINE);
            text_font(FONT_UI);
            for (int c = 0; c < 3; c++) {
                float o = (c - 1) * 16 * k + fmodf(g.t * 40 * k, 16 * k);
                float ax = cx + cosf(ang) * (60 * k + o), ay = by - 46 * k + sinf(ang) * (24 * k + o * 0.3f), s = 1.0f - 0.27f * c;
                chevron(ax, ay, ang, 15 * k, rgba(12, 18, 32, (u8)(190 * s)));
                chevron(ax, ay, ang, 11 * k, rgba(255, 255, 255, (u8)(220 * s)));
            }
        } else if (off) {
            float t = minf(fabsf(hx / (cosf(ang) + 1e-4f)), fabsf(hy / (sinf(ang) + 1e-4f)));
            chevron(cx + cosf(ang) * t, cy + sinf(ang) * t, ang, 15 * k, rgba(12, 18, 32, 140));
            chevron(cx + cosf(ang) * (t - 2 * k), cy + sinf(ang) * (t - 2 * k), ang, 12 * k, GOLDC);
        }
    }

    // position block (top left)
    int place = r->finished ? r->finish_place : r->place;
    float bx = sl, by = st;
    if (g.n > 1) {
        panel(bx, by, 112 * k, 58 * k, 12 * k, 1.0f);
        d2_skew_rect(bx, by, 5 * k, 58 * k, 12 * k, PLAYER_COLORS[v->racer]);
        char num[4];
        snprintf(num, sizeof num, "%d", place);
        text_font(FONT_DISPLAY);
        float ps = 54 * k;
        text_draw(num, bx + 40 * k, by + 30 * k, ps, ALIGN_CENTER, WHITE, NO_OUTLINE);
        text_draw(gl_ordinal(place), bx + 58 * k, by + 19 * k, 20 * k, ALIGN_LEFT, place_color(place), NO_OUTLINE);
        char of[8];
        snprintf(of, sizeof of, "/%d", g.n);
        text_draw(of, bx + 58 * k, by + 40 * k, 17 * k, ALIGN_LEFT, MUTED, NO_OUTLINE);
        by += 64 * k;
    }
    // lap bar
    {
        char lap[24];
        int shown = r->lap + 1 > gC.laps ? gC.laps : r->lap + 1;
        bool final = r->lap == gC.laps - 1 && !r->finished && gC.laps > 1;
        float w = 112 * k, h = 24 * k;
        if (!lite()) d2_skew_shadow(bx, by + 2, w, h, 8 * k, 0, 6, rgba(0, 10, 30, 40));
        d2_skew_rect(bx, by, w, h, 8 * k, final ? rgb(228, 64, 52) : LIGHT);
        text_font(FONT_UI);
        text_draw(final ? "FINAL LAP" : "LAP", bx + 12 * k, by + h * 0.5f, cap(13, k), ALIGN_LEFT, final ? WHITE : CAPTION, NO_OUTLINE);
        if (!final) {
            snprintf(lap, sizeof lap, "%d/%d", shown, gC.laps);
            text_font(FONT_DISPLAY);
            text_draw(lap, bx + w - 8 * k, by + h * 0.52f, 20 * k, ALIGN_RIGHT, INK, NO_OUTLINE);
        }
    }
    // time and rings (top right)
    {
        char tb[16], rb[16];
        gl_format_time(tb, sizeof tb, (r->finished ? r->finish_time : r->dnf ? g.end_race_t : g.race_t) + g.penalty);
        float w = 140 * k, h = 40 * k, x = sr - w - 12 * k, y = st;
        panel(x, y, w, h, 12 * k, 1.0f);
        hud_digits(tb, x + w - 6 * k, y + h * 0.52f, 30 * k, ALIGN_RIGHT, WHITE);
        text_font(FONT_DISPLAY);
        int done = r->finished ? gC.nrings : r->next_ring;
        snprintf(rb, sizeof rb, "%d/%d", done, gC.nrings);
        float y2 = y + h + 6 * k, h2 = 24 * k;
        // quadrants keep only time, lap and place up top
        if (g.nviews <= 2) {
            if (!lite()) d2_skew_shadow(x + 20 * k, y2 + 2, w - 20 * k, h2, 8 * k, 0, 6, rgba(0, 10, 30, 40));
            d2_skew_rect(x + 20 * k, y2, w - 20 * k, h2, 8 * k, LIGHT);
            float pp = r->pass_t < 0.3f ? 1.0f + 0.35f * (1.0f - ease_out_back(r->pass_t / 0.3f)) : 1.0f;
            if (!lite()) {
                d2_ring(x + 36 * k, y2 + h2 * 0.5f, 6.5f * k * pp, 2.2f * k, 0, TAU_F, GOLDC);
                if (r->pass_t < 0.45f) {
                    float a0 = TAU_F * ease_out_cubic(r->pass_t / 0.45f);
                    d2_ring(x + 36 * k, y2 + h2 * 0.5f, 6.5f * k * pp, 2.4f * k, a0, a0 + 1.1f, WHITE);
                }
            } else {
                d2_rect(x + 31 * k, y2 + h2 * 0.5f - 3 * k * pp, 6 * k * pp, 6 * k * pp, GOLDC);
            }
            text_font(FONT_UI);
            text_draw("HOOPS", x + 48 * k, y2 + h2 * 0.5f, cap(13, k), ALIGN_LEFT, CAPTION, NO_OUTLINE);
            text_font(FONT_DISPLAY);
            text_draw(rb, x + w - 6 * k, y2 + h2 * 0.52f, 20 * k * pp, ALIGN_RIGHT, INK, NO_OUTLINE);
            if (r->perfect_chain >= 2) {
                char cb[24];
                snprintf(cb, sizeof cb, "CHAIN x%d", r->perfect_chain);
                float y3 = y2 + h2 + 6 * k;
                d2_skew_rect(x + 40 * k, y3, w - 40 * k, 20 * k, 7 * k, r->perfect_chain >= 3 ? GOLDC : rgba(255, 255, 255, 200));
                text_draw(cb, x + w - 6 * k, y3 + 10.5f * k, 16 * k, ALIGN_RIGHT, INK, NO_OUTLINE);
            }
        }
        text_font(FONT_UI);
    }
    // ladder objective line under the time, once the countdown over the same spot is gone
    float show = g.phase == PH_INTRO ? 0 : smoothstep(0.5f, 0.9f, g.race_t);
    if (g.stage >= 0 && g.stage_goal[0] && show > 0) {
        float w = text_width(g.stage_goal, 15 * k) + 24 * k, x = sr - w - 7 * k, y = st + 100 * k;
        d2_skew_rect(x, y, w, 22 * k, 7 * k, with_alpha(PANEL0, show));
        text_draw(g.stage_goal, x + w - 8 * k, y + 11 * k, 15 * k, ALIGN_RIGHT, with_alpha(rgba(255, 255, 255, 230), show), NO_OUTLINE);
        if (gl_star_hunt()) {
            float sx = sr - 19 * k, sy = y + 39 * k, sw = (gC.nstar * 24 + 6) * k;
            d2_skew_rect(sr - sw - 7 * k, y + 26 * k, sw, 26 * k, 7 * k, with_alpha(PANEL0, show));
            for (int i = gC.nstar - 1; i >= 0; i--, sx -= 24 * k) {
                bool got = __builtin_popcount(r->star_mask) > i;
                d2_star(sx, sy, 10 * k, 0, with_alpha(got ? GOLDC : rgba(255, 255, 255, 90), show));
            }
        }
    }
    boost_gauge(v, sl, sb, k);
    // quadrants share one map at the screen center instead of four small ones
    if (g.nviews <= 2) {
        float ms = 118 * k;
        minimap(v, sr - ms, sb - ms, ms, k);
    }
    pops(v, k);

    bool out_of_time = r->dnf && g.phase == PH_END;
    if ((r->finished || out_of_time) && !(g.stage >= 0 && g.phase == PH_END)) {
        float t = out_of_time ? g.end_t : g.race_t - r->finish_time;
        float in = ease_out_cubic(t / 0.35f);
        char big[16], tb[16];
        if (out_of_time) snprintf(tb, sizeof tb, "Out of time");
        else gl_format_time(tb, sizeof tb, r->finish_time + g.penalty);
        // the finish banner crosses the middle of the screen: stay clear of it
        float cx = v->x + v->w * 0.5f, cy = v->y + v->h * (g.nviews == 1 ? 0.7f : v->y > 0 ? 0.62f : 0.42f);
        float w = 300 * k, h = 62 * k, x = cx - w * 0.5f - (1 - in) * 60 * k;
        panel(x, cy - h * 0.5f, w, h, 16 * k, in);
        d2_skew_rect(x, cy - h * 0.5f, 6 * k, h, 16 * k, with_alpha(PLAYER_COLORS[v->racer], in));
        text_font(FONT_DISPLAY);
        if (g.n > 1) {
            snprintf(big, sizeof big, "%d%s", place, gl_ordinal(place));
            text_draw(big, x + 24 * k, cy, 44 * k, ALIGN_LEFT, with_alpha(place_color(place), in), NO_OUTLINE);
        } else {
            text_draw("FINISH", x + 24 * k, cy, 36 * k, ALIGN_LEFT, with_alpha(WHITE, in), NO_OUTLINE);
        }
        text_draw(tb, x + w - 6 * k, cy, 34 * k, ALIGN_RIGHT, with_alpha(WHITE, in), NO_OUTLINE);
        text_font(FONT_UI);
    }
    scissor_full();
}

static void standings(float x, float y, float k) {
    for (int p = 0; p < g.n; p++) {
        int i = g.order[p];
        const GlRacer* r = &g.r[i];
        float yy = y + p * 30 * k, w = 196 * k, h = 26 * k;
        d2_skew_rect(x, yy, w, h, 8 * k, rgba(14, 20, 34, 200));
        d2_skew_rect(x, yy, 26 * k, h, 8 * k, p == 0 ? GOLDC : rgba(255, 255, 255, 230));
        d2_rect(x + 32 * k, yy + 5 * k, 4 * k, h - 10 * k, PLAYER_COLORS[i]);
        char line[8];
        snprintf(line, sizeof line, "%d", r->finished ? r->finish_place : p + 1);
        text_font(FONT_DISPLAY);
        text_draw(line, x + 15 * k, yy + h * 0.52f, 18 * k, ALIGN_CENTER, INK, NO_OUTLINE);
        text_font(FONT_UI);
        text_draw(g.peb[i].name, x + 44 * k, yy + h * 0.5f, text_fit(g.peb[i].name, 15 * k, (r->finished ? 92 : 144) * k), ALIGN_LEFT, WHITE, NO_OUTLINE);
        if (r->finished) {
            char tb[16];
            gl_format_time(tb, sizeof tb, r->finish_time);
            text_font(FONT_DISPLAY);
            text_draw(tb, x + w - 4 * k, yy + h * 0.52f, 16 * k, ALIGN_RIGHT, rgba(255, 255, 255, 220), NO_OUTLINE);
            text_font(FONT_UI);
        }
    }
}

// controls hint pill, above the row the boost gauges and maps live on
static void hint(const char* line, float a) {
    if (a <= 0) return;
    float s = 18, h = 36, room = g.nviews == 1 ? UI_W - 2 * (UI_SAFE_X + 118 + 14) : UI_W - 2 * UI_SAFE_X;
    float tw = hud_glyph_text_width(line, s);
    if (tw + 44 > room) { s *= (room - 44) / tw; tw = room - 44; }
    float w = tw + 44, x = UI_W * 0.5f - w * 0.5f, y = g.nviews == 1 ? 370 : 376;
    d2_skew_shadow(x - 9, y + 3, w + 9, h, 8, 0, 10, rgba(0, 16, 40, (u8)(64 * a)));
    d2_skew_rect(x, y, w, h, 8, rgba(255, 255, 255, (u8)(240 * a)));
    d2_skew_rect(x - 9, y, 6, h, 8, with_alpha(ACCENT, a));
    hud_glyph_text(line, x + 22, y + h * 0.5f, s, ALIGN_LEFT, with_alpha(INK, a), NO_OUTLINE);
}

void gl_hud_global(void) {
    text_font(FONT_UI);
    if (g.nviews == 2) {
        d2_rect(0, UI_H * 0.5f - 1.5f, UI_W, 3, rgb(10, 14, 24));
    } else if (g.nviews >= 3) {
        d2_rect(0, UI_H * 0.5f - 1.5f, UI_W, 3, rgb(10, 14, 24));
        d2_rect(UI_W * 0.5f - 1.5f, 0, 3, UI_H, rgb(10, 14, 24));
    }
    float ct = g.t - COUNT_FROM;
    if (g.nviews >= 3 && g.nhumans != 3 && ct > 4.0f) {   // the countdown needs the middle first
        GlView tmp = g.view[0];
        tmp.racer = -1;
        float ms = 104;
        minimap(&tmp, UI_W * 0.5f - ms * 0.5f, UI_H * 0.5f - ms * 0.5f, ms, 0.85f);
    }
    if (g.nhumans == 3) {
        // the spare quadrant becomes a live race overview
        float x = UI_W * 0.5f + 1.5f, y = UI_H * 0.5f + 1.5f, w = UI_W * 0.5f - 1.5f, h = UI_H * 0.5f - 1.5f;
        d2_rect_grad(x, y, w, h, rgb(24, 36, 58), rgb(14, 22, 38));
        GlView tmp = g.view[0];
        tmp.racer = g.order[0];
        float ms = minf(minf(h - 30, w * 0.45f), UI_W - UI_SAFE_X - (x + 188));   // right of the standings
        minimap(&tmp, UI_W - UI_SAFE_X - ms, y + (h - ms) * 0.5f, ms, 0.9f);
        standings(x + 14, y + 44, 0.8f);
        text_font(FONT_DISPLAY);
        text_draw("STANDINGS", x + 16, y + 24, 18, ALIGN_LEFT, WHITE, NO_OUTLINE);
        text_font(FONT_UI);
    }
    if (g.nhumans == 0 && g.phase != PH_INTRO) {
        const GlView* v = &g.view[0];
        standings(UI_SAFE_X, 150, 0.85f);
        char buf[40];
        snprintf(buf, sizeof buf, "LIVE  \xb7  %s", g.peb[v->racer].name);
        float w = text_width(buf, 15) + 36;
        float ly = UI_H - UI_SAFE_Y - 30;
        d2_skew_rect(UI_W * 0.5f - w * 0.5f, ly, w, 26, 8, rgba(14, 20, 34, 190));
        d2_skew_rect(UI_W * 0.5f - w * 0.5f, ly, 5, 26, 8, PLAYER_COLORS[v->racer]);
        text_draw(buf, UI_W * 0.5f + 4, ly + 13, 15, ALIGN_CENTER, WHITE, NO_OUTLINE);
    }
    if (g.phase == PH_INTRO || g.t < 5.0f) {
        if (ct >= 0) hud_countdown(ct);
        if (g.nhumans > 0 && g.t < 4.6f) hint(g.no_boost ? "[PTR] Point to steer   [B] Air brake" : "[PTR] Point to steer   [A] Boost   [B] Air brake", 1.0f - smoothstep(3.8f, 4.6f, g.t));
    }
    if (g.phase == PH_INTRO && g.t < 3.0f) {
        // lower-third title card
        float in = ease_out_cubic(g.t / 0.45f), out = smoothstep(2.4f, 3.0f, g.t);
        float a = in * (1.0f - out);
        // split screens keep it off the lower players' own blocks
        float x = (lite() ? UI_W * 0.5f - 173 : UI_SAFE_X + 8) + (1 - in) * 30 + out * 40, y = lite() ? 306 : UI_H * 0.62f;
        char sub[96];
        if (g.stage >= 1) snprintf(sub, sizeof sub, "Stage %d  \xb7  %s", g.stage, g.stage_goal);
        else if (g.stage == 0) snprintf(sub, sizeof sub, "%s", g.stage_goal);
        else snprintf(sub, sizeof sub, "%d laps  \xb7  %d hoops", gC.laps, gC.nrings);
        panel(x, y, maxf(330, text_width(sub, 17) + 44), 58, 16, a);
        d2_skew_rect(x, y, 6, 58, 16, with_alpha(ACCENT, a));
        text_font(FONT_DISPLAY);
        text_draw(g.stage >= 0 ? g.stage_name : "SKY HOOPS", x + 22, y + 22, 30, ALIGN_LEFT, with_alpha(WHITE, a), NO_OUTLINE);
        text_font(FONT_UI);
        text_draw(sub, x + 22, y + 44, 17, ALIGN_LEFT, with_alpha(rgb(200, 214, 232), a), NO_OUTLINE);
    }
    if (g.leader_done && g.phase == PH_RACE && g.finished_count < g.n) hud_timer(20.0f - (g.race_t - g.leader_done_t));
    if (g.phase == PH_END) hud_banner(g.time_up ? "TIME UP" : "FINISH", g.end_t, rgb(30, 150, 210));
    text_font(FONT_UI);
}

// menu emblem: a sport glider banking through a golden hoop
void gl_draw_icon(float cx, float cy, float size, float t) {
    float s = size * 0.5f;
    float bob = sinf(t * 2.0f) * s * 0.04f;
    d2_rrect_grad(cx - s, cy - s, s * 2, s * 2, s * 0.18f, rgb(92, 176, 236), rgb(30, 110, 190));
    d2_rect_grad(cx - s * 0.9f, cy + s * 0.45f, s * 1.8f, s * 0.42f, rgba(255, 255, 255, 0), rgba(255, 255, 255, 50));
    float rx = cx + s * 0.18f, ry = cy - s * 0.04f;
    d2_ring(rx, ry, s * 0.56f, s * 0.07f, 0, TAU_F, rgb(255, 204, 80));
    d2_ring(rx, ry, s * 0.62f, s * 0.03f, 0, TAU_F, rgba(255, 220, 140, 120));
    for (int i = 0; i < 3; i++) {
        float y = cy + bob - s * 0.06f + i * s * 0.1f;
        d2_line(cx - s * 0.85f, y, cx - s * 0.4f, y, s * 0.025f, rgba(255, 255, 255, 170));
    }
    float gx = cx - s * 0.02f, gy = cy + bob;
    d2_tri(gx + s * 0.62f, gy - s * 0.06f, gx - s * 0.6f, gy - s * 0.3f, gx - s * 0.2f, gy + s * 0.02f, WHITE);
    d2_tri(gx + s * 0.62f, gy - s * 0.06f, gx - s * 0.6f, gy - s * 0.3f, gx - s * 0.5f, gy - s * 0.24f, rgb(58, 209, 128));
    d2_line(gx + s * 0.05f, gy - s * 0.06f, gx - s * 0.02f, gy + s * 0.16f, s * 0.03f, rgb(30, 36, 50));
    d2_circle(gx - s * 0.03f, gy + s * 0.22f, s * 0.07f, rgb(30, 36, 50));
    d2_ring(rx, ry, s * 0.56f, s * 0.07f, 0.55f * PI_F, 0.92f * PI_F, rgb(255, 204, 80));
}
