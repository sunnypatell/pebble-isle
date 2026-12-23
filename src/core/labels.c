// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "labels.h"
#include "draw2d.h"
#include "gfx.h"

#include <stdio.h>

#define MAX_LABELS 32
#define MAX_IDS 256
#define TEXT_SIZE 15.0f
#define PAD_X 10.0f
#define SKEW 5.0f
#define H 22.0f
#define GAP 3.0f

typedef struct {
    int id, prio;
    float ax, ay, w;
    float x, y;            // placed top-left
    char text[24];
    GXColor bg, fg;
    float alpha;
} Label;

static Label s_l[MAX_LABELS];
static int s_n;
static float s_off[MAX_IDS];       // smoothed vertical displacement per id
static float s_side[MAX_IDS];      // and sideways, for labels held under a roof
static u32 s_seen[MAX_IDS];
static u32 s_frame;
static float s_roof_l, s_roof_r, s_roof_y;
static u32 s_roof_frame;

void labels_begin(void) { s_n = 0; s_frame++; }

void labels_roof(float x0, float x1, float y) { s_roof_l = x0; s_roof_r = x1; s_roof_y = y; s_roof_frame = s_frame; }

void labels_add(int id, float ax, float ay, const char* text, GXColor bg, GXColor fg, int priority, float alpha) {
    if (s_n >= MAX_LABELS || alpha <= 0.01f || !text) return;
    Label* l = &s_l[s_n++];
    l->id = ((id % MAX_IDS) + MAX_IDS) % MAX_IDS;
    l->prio = priority;
    l->ax = ax; l->ay = ay;
    snprintf(l->text, sizeof l->text, "%s", text);
    l->w = text_width(l->text, TEXT_SIZE) + PAD_X * 2;
    l->bg = bg; l->fg = fg.r + fg.g + fg.b == 765 ? ink_on(bg) : fg; l->alpha = saturate(alpha);
}

static bool overlaps(float x, float y, float w, const Label* o) {
    return x < o->x + o->w + GAP && x + w + GAP > o->x && y < o->y + H + GAP && y + H + GAP > o->y;
}

void labels_draw(void) {
    if (s_n == 0) return;
    // place high priority first, then labels nearer the bottom of the screen (closer to camera)
    int order[MAX_LABELS] = {0};
    for (int i = 0; i < s_n; i++) order[i] = i;
    for (int i = 1; i < s_n; i++)
        for (int j = i; j > 0; j--) {
            Label *a = &s_l[order[j - 1]], *b = &s_l[order[j]];
            if (a->prio > b->prio || (a->prio == b->prio && a->ay >= b->ay)) break;
            int t = order[j]; order[j] = order[j - 1]; order[j - 1] = t;
        }
    // panels are drawn over the labels, so this frame goes by where they were on the last one
    float roof = s_roof_frame + 1 >= s_frame ? s_roof_y : 0;
    for (int k = 0; k < s_n; k++) {
        Label* l = &s_l[order[k]];
        // tags live inside the title-safe area: a tv may crop anything outside it
        float top = UI_SAFE_Y, bot = UI_H - UI_SAFE_Y - H;
        float x = clampf(l->ax - l->w * 0.5f, UI_SAFE_X, UI_W - UI_SAFE_X - l->w);
        float y0 = clampf(l->ay - H - 8, top, bot);
        float y = y0;
        for (int iter = 0; iter < 8; iter++) {
            bool moved = false;
            for (int p = 0; p < k; p++) {
                Label* o = &s_l[order[p]];
                if (overlaps(x, y, l->w, o)) { y = o->y - H - GAP; moved = true; }
            }
            if (!moved) break;
        }
        float x1 = x;
        if (y < roof && y0 >= roof && x < s_roof_r && x + l->w > s_roof_l) {
            // the stack would climb behind the panel above: step aside, away from its middle
            bool left = l->ax < (s_roof_l + s_roof_r) * 0.5f;
            y = y0;
            for (int iter = 0; iter < 8; iter++) {
                bool moved = false;
                for (int p = 0; p < k; p++) {
                    Label* o = &s_l[order[p]];
                    if (overlaps(x1, y, l->w, o)) { x1 = left ? o->x - l->w - GAP : o->x + o->w + GAP; moved = true; }
                }
                if (!moved) break;
            }
        } else if (y < top) {
            // no room above: stack downward from the safe top instead
            y = top;
            for (int iter = 0; iter < 8; iter++) {
                bool moved = false;
                for (int p = 0; p < k; p++) {
                    Label* o = &s_l[order[p]];
                    if (overlaps(x, y, l->w, o)) { y = o->y + H + GAP; moved = true; }
                }
                if (!moved) break;
            }
        }
        float target = y - y0;
        // new on screen: no slide-in. in a split screen each view counts as a frame here
        if (s_frame - s_seen[l->id] > MAX_PLAYERS) { s_off[l->id] = target; s_side[l->id] = x1 - x; }
        s_side[l->id] = approach(s_side[l->id], x1 - x, 16.0f);
        s_off[l->id] = approach(s_off[l->id], target, 16.0f);
        s_seen[l->id] = s_frame;
        l->x = clampf(x + s_side[l->id], UI_SAFE_X, UI_W - UI_SAFE_X - l->w);
        l->y = clampf(y0 + s_off[l->id], top, bot);
    }
    for (int k = s_n - 1; k >= 0; k--) {
        Label* l = &s_l[order[k]];
        float a = l->alpha;
        float cx = l->x + l->w * 0.5f, bottom = l->y + H;
        bool displaced = (l->ay - 8) - bottom > 6;
        bool below = l->y + H * 0.5f > l->ay - 2;
        GXColor bg = with_alpha(l->bg, a * 0.94f);
        d2_skew_shadow(l->x, l->y + 2, l->w - SKEW, H, SKEW, 0, 7, rgba(0, 10, 30, (u8)(70 * a)));
        if (below) {
            // pushed under its anchor (the anchor sits in the top margin): lead up to it
            d2_line(l->ax, l->ay - 2, cx, l->y, 2.0f, with_alpha(l->bg, a * 0.8f));
            d2_circle(l->ax, l->ay - 2, 3.0f, with_alpha(l->bg, a));
        } else if (displaced) {
            d2_line(l->ax, l->ay - 2, cx, bottom, 2.0f, with_alpha(l->bg, a * 0.8f));
            d2_circle(l->ax, l->ay - 2, 3.0f, with_alpha(l->bg, a));
        } else {
            d2_tri(cx - 6, bottom - 1, cx + 6, bottom - 1, cx, bottom + 6, bg);
        }
        d2_skew_rect(l->x, l->y, l->w - SKEW, H, SKEW, bg);
        text_draw(l->text, cx, l->y + H * 0.5f, TEXT_SIZE, ALIGN_CENTER, with_alpha(l->fg, a), NO_OUTLINE);
    }
}
