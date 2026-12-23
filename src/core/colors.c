// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the colors that say who and good or bad, in one set per kind of color vision
#include "common.h"

#include <string.h>

typedef struct { GXColor seat[MAX_PLAYERS], dark[MAX_PLAYERS], paint[MAX_PLAYERS]; } SeatSet;

#define SEAT  {{236, 74, 66, 255}, {44, 132, 244, 255}, {255, 216, 36, 255}, {72, 212, 150, 255}}
#define DARK  {{138, 20, 38, 255}, {14, 76, 170, 255}, {144, 98, 0, 255}, {16, 132, 86, 255}}
#define PAINT {{200, 32, 32, 255}, {24, 90, 204, 255}, {252, 204, 40, 255}, {62, 176, 126, 255}}

// each set is spaced in lightness as well as hue for the eyes it is named after, and stays red, blue,
// yellow and green or aqua for everyone else on the sofa. white lettering reads on every dark tone
static const SeatSet SETS[SIGHT_COUNT] = {
    [SIGHT_STANDARD] = {SEAT, DARK, PAINT},
    [SIGHT_PROTAN] = {{{206, 34, 40, 255}, {62, 86, 204, 255}, {252, 206, 28, 255}, {104, 232, 250, 255}},
                      {{120, 14, 28, 255}, {40, 46, 132, 255}, {142, 108, 8, 255}, {10, 130, 140, 255}},
                      {{192, 28, 24, 255}, {44, 58, 168, 255}, {250, 216, 40, 255}, {72, 212, 244, 255}}},
    [SIGHT_DEUTAN] = {{{196, 40, 64, 255}, {20, 96, 210, 255}, {255, 216, 24, 255}, {112, 236, 238, 255}},
                      {{112, 24, 34, 255}, {20, 56, 146, 255}, {168, 102, 12, 255}, {24, 132, 132, 255}},
                      {{164, 34, 34, 255}, {12, 66, 172, 255}, {254, 212, 40, 255}, {96, 214, 238, 255}}},
    [SIGHT_TRITAN] = {{{208, 56, 30, 255}, {66, 92, 196, 255}, {255, 222, 96, 255}, {64, 244, 184, 255}},
                      {{132, 18, 40, 255}, {44, 44, 132, 255}, {136, 112, 16, 255}, {0, 132, 116, 255}},
                      {{176, 46, 28, 255}, {50, 68, 176, 255}, {254, 212, 84, 255}, {56, 226, 176, 255}}},
};

GXColor PLAYER_COLORS[MAX_PLAYERS] = SEAT;
GXColor PLAYER_COLORS_DARK[MAX_PLAYERS] = DARK;
GXColor PAINT_COLORS[MAX_PLAYERS] = PAINT;

static int s_sight;

void colors_set(int sight) {
    s_sight = clampi(sight, 0, SIGHT_COUNT - 1);
    const SeatSet* s = &SETS[s_sight];
    memcpy(PLAYER_COLORS, s->seat, sizeof PLAYER_COLORS);
    memcpy(PLAYER_COLORS_DARK, s->dark, sizeof PLAYER_COLORS_DARK);
    memcpy(PAINT_COLORS, s->paint, sizeof PAINT_COLORS);
}

int colors_sight(void) { return s_sight; }

GXColor signal_color(GXColor c) {
    // tritan eyes keep red and green well apart
    if (s_sight != SIGHT_PROTAN && s_sight != SIGHT_DEUTAN) return c;
    if (c.g > c.r && c.g > c.b) return rgba(c.r * 3 / 4, c.g * 5 / 8, minf(255, c.g * 1.2f), c.a);
    if (c.g * 5 < c.r * 3) return rgba(minf(255, c.r * 1.08f), c.r * 5 / 9, c.b / 3, c.a);
    return c;
}
