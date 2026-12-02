// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// challenge ladder: handcrafted solo stages that escalate rivals, raft layouts and hazards
#include "bumper.h"

#define B PERS_BULLY
#define T PERS_TURTLE
#define S PERS_SHARK

const BbStage BB_STAGES[] = {
    // name               brief                                            n  behaviours  skills     raft            shrink ball wave len
    {"Warm-Up",           "One rival. Push them off the edge.",            1, {B, B, B}, {0, 0, 0}, SHAPE_FULL,     16, 0, 0, 40},
    {"Company",           "Two rivals. Let them tangle, then strike.",     2, {B, T, B}, {0, 0, 0}, SHAPE_FULL,     16, 0, 0, 40},
    {"Hold the Line",     "A turtle braces. Shake to spin through it.",    1, {T, T, T}, {0, 0, 0}, SHAPE_SMALL,    14, 0, 0, 40},
    {"Rebound",           "Balls drop in all round. Use the bounce.",      2, {S, B, B}, {0, 0, 0}, SHAPE_FULL,     16, 6, 0, 40},
    {"Swell",             "Waves roll through. Stay upwind.",              2, {B, S, B}, {1, 0, 0}, SHAPE_FULL,     14, 0, 7, 40},
    {"The Ring",          "No middle to hide in.",                         3, {B, T, S}, {0, 0, 0}, SHAPE_RING,     16, 0, 0, 40},
    {"Bruisers",          "Three bullies. Brace on the hit to counter.",   3, {B, B, B}, {1, 0, 0}, SHAPE_FULL,     14, 0, 0, 40},
    {"Crumble",           "The raft is already breaking up.",              2, {S, T, S}, {1, 1, 1}, SHAPE_SMALL,     4, 0, 0, 40},
    {"Crescent",          "Half a raft and two sharks.",                   2, {S, S, S}, {1, 1, 1}, SHAPE_CRESCENT, 14, 0, 0, 40},
    {"Squall",            "Waves and balls together.",                     3, {B, S, T}, {1, 1, 1}, SHAPE_FULL,     12, 10, 11, 40},
    {"Shell Game",        "Two hard turtles. Break their guard.",          2, {T, T, T}, {2, 2, 2}, SHAPE_SMALL,    12, 0, 0, 40},
    {"Islands",           "Three pads, three bridges, three rivals.",      3, {S, B, S}, {1, 2, 1}, SHAPE_ISLANDS,  14, 0, 0, 40},
    {"Shark Tank",        "They wait for your mistake.",                   3, {S, S, S}, {2, 2, 2}, SHAPE_STAR,     12, 0, 0, 40},
    {"Last Plank",        "A tiny raft against three.",                    3, {B, T, S}, {2, 2, 1}, SHAPE_TINY,     10, 9, 0, 35},
    {"Champion",          "Everyone, everything, at full strength.",       3, {B, S, T}, {2, 2, 2}, SHAPE_FULL,     12, 9, 10, 40},
};

const int BB_STAGE_COUNT = sizeof BB_STAGES / sizeof BB_STAGES[0];
