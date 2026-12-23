// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "pointer.h"
#include "gfx.h"

// the part of the camera's 1024x768 view that lies over the screen
#define CAM_W 560.0f
#define CAM_H 420.0f
#define PAST 8

typedef struct {
    float mx, my, turn;            // this frame's reports: middle of the bar and its lean, summed
    int   n;
    float bar_x, bar_y;            // how far the bar stands from the middle of the screen, camera pixels
    float lean;                    // smoothed lean of the bar, radians
    float x, y, vx, vy;            // smoothed pointer, not held to the screen
    float hx[PAST], hy[PAST];      // where it was shown, a frame each
    int   head, leaps;
    float lost;                    // seconds since the bar was seen
    bool  seen;
    float hold, kx, ky, ox, oy;    // seconds a shake keeps the pointer in place, where, and how far off that is
    V3    down, swing;             // gravity, and the strongest pull of the last swing
    float peak, since, rest, spent;
    int   swings;
    bool  live, hit, calm;
} Track;

static Track s_track[WPAD_MAX_DEVICES];

static float follow(float hz, float dt) { float k = TAU_F * hz * dt; return k / (1 + k); }

// a hard jolt is a shake, and so are three softer swings back and forth: moving to aim takes two
static void feel(Track* t, V3 g) {
    if (!t->live) { t->down = g; t->live = true; }
    V3 a = v3_sub(g, t->down);
    t->down = v3_add(t->down, v3_scale(a, 0.02f));
    float pull = v3_len(a);
    t->peak = maxf(t->peak, pull);
    if (v3_len(g) > 2.6f || pull > 2.2f) t->hit = true;
    if (pull < 0.9f) return;
    if (!t->swings || v3_dot(a, t->swing) < 0) {
        t->swing = a;
        t->since = 0;
        if (++t->swings >= 3) t->hit = true;
    } else if (pull > v3_len(t->swing)) {
        t->swing = a;
    }
}

void pointer_report(int c, const struct ir_t* ir, V3 g) {
    if (c < 0 || c >= WPAD_MAX_DEVICES) return;
    Track* t = &s_track[c];
    if (ir->raw_valid) {
        const struct sb_t* b = &ir->sensorbar;
        t->mx += (b->dots[0].x + b->dots[1].x) * 256.0f;
        t->my += (b->dots[0].y + b->dots[1].y) * 256.0f;
        t->turn += wrap_pi(b->angle * PI_F / 180.0f - t->lean);
        t->n++;
        t->bar_x = ir->offset[0];
        t->bar_y = ir->offset[1];
    }
    feel(t, g);
}

static void track(Track* t, float dt) {
    if (t->n == 0) {
        bool edge = t->x < 40 || t->x > UI_W - 40 || t->y < 40 || t->y > UI_H - 40;
        t->lost += dt;
        if (t->lost > (edge ? 0.6f : 0.3f)) t->seen = false;
        return;
    }
    t->lost = 0;
    // three metres away the bar is so short that its lean is mostly noise, so that follows slowly
    float mx = t->mx / t->n, my = t->my / t->n, turn = t->turn / t->n;
    t->lean = wrap_pi(t->lean + turn * (t->seen ? saturate(0.12f + fabsf(turn) * 2.0f) : 1.0f));
    float cr = cosf(t->lean), sr = sinf(t->lean);
    float x = (cr * mx - sr * my - t->bar_x) * UI_W / CAM_W + UI_W * 0.5f;
    float y = (sr * mx + cr * my - t->bar_y) * UI_H / CAM_H + UI_H * 0.5f;
    float dx = x - t->x, dy = y - t->y;
    if (!t->seen) {
        t->x = x; t->y = y;
        t->vx = t->vy = 0;
        t->seen = true;
    } else if (dx * dx + dy * dy < 190.0f * 190.0f || ++t->leaps > 2) {   // a lamp can pass for the bar for a moment
        t->leaps = 0;
        // firm at rest, quick once it moves
        float kv = follow(2.0f, dt);
        t->vx += (dx / dt - t->vx) * kv;
        t->vy += (dy / dt - t->vy) * kv;
        float k = follow(1.2f + 0.03f * maxf(0, sqrtf(t->vx * t->vx + t->vy * t->vy) - 80.0f), dt);
        t->x += dx * k;
        t->y += dy * k;
    }
    t->mx = t->my = t->turn = 0;
    t->n = 0;
}

// one gesture is one shake, however long it goes on; past 0.6 s it is a new one
static bool shook(Track* t, float dt) {
    t->since += dt;
    if (t->since > 0.3f) t->swings = 0;
    t->spent += dt;
    t->rest = t->peak < 0.6f ? t->rest + dt : 0;
    t->calm |= t->rest > 0.06f;
    bool hit = t->hit && ((t->calm && t->spent > 0.23f) || t->spent > 0.6f);
    t->peak = 0;
    t->hit = false;
    if (hit) {
        t->calm = false;
        t->spent = 0;
        t->swings = 0;
    }
    return hit;
}

void pointer_frame(int c, Pad* p) {
    Track* t = &s_track[c];
    float dt = 1.0f / gfx_refresh_hz();
    track(t, dt);
    p->shake = shook(t, dt);
    // a shake throws the pointer about: it stays where it was before
    if (p->shake) {
        int b = (t->head + PAST - 5) % PAST;
        if (t->hold <= 0) { t->kx = t->hx[b]; t->ky = t->hy[b]; }
        t->hold = 0.7f;
    }
    if (t->hold > 0) {
        t->hold = t->rest > 0.08f ? 0 : t->hold - dt;
        t->ox = t->kx - t->x;
        t->oy = t->ky - t->y;
    } else {
        t->ox -= t->ox * 12.0f * dt;
        t->oy -= t->oy * 12.0f * dt;
    }
    float x = t->x + t->ox, y = t->y + t->oy;
    t->head = (t->head + 1) % PAST;
    t->hx[t->head] = x;
    t->hy[t->head] = y;
    // past the edge the camera often still sees the bar: the pointer waits there instead of vanishing
    p->ptr_valid = t->seen;
    if (!t->seen) return;
    p->px = clampf(x, 0, UI_W);
    p->py = clampf(y, 0, UI_H);
}
