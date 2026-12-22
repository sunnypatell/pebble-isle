// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// cpu drummers: a hand that is never exactly on the grid. each press lands at a personal bias
// plus a slowly wandering tempo sense plus per-stroke scatter, with the odd flam, lapses that
// come in little runs, a shaken hand after a miss and the other stroke on fast alternations
#include "beat.h"

const char* const STYLE_NAME[STYLE_COUNT + 1] = {"metronome", "show-off", "dragger", "human"};

// by skill: scatter (s), lapse and wrong-stroke chance per note. the personalities below all play a
// little tighter than this, so a normal circle is level with a person who scatters 30 ms
static const float SD[3] = {0.060f, 0.035f, 0.0205f};
static const float LAPSE[3] = {0.080f, 0.028f, 0.009f};
static const float WRONG[3] = {0.065f, 0.022f, 0.007f};
// the plain human hand: casual, practiced, sharp
static const float HUMAN_SD[3] = {0.048f, 0.030f, 0.018f};

static float gauss(Rng* r) { return (rng_f(r) + rng_f(r) + rng_f(r) + rng_f(r) - 2.0f) * 1.732f; }

void brain_init(Brain* b, int style, int skill, u32 seed) {
    memset(b, 0, sizeof *b);
    b->style = (u8)clampi(style, 0, STYLE_HUMAN);
    b->skill = (u8)clampi(skill, 0, 2);
    b->rng.s = seed * 2654435761u + 0x51ed27u;
    b->sd = b->style == STYLE_HUMAN ? HUMAN_SD[b->skill] : SD[b->skill];
    b->lapse = LAPSE[b->skill];
    b->wrong = WRONG[b->skill];
    b->drift_sd = b->sd * 0.35f;
    switch (b->style) {
        case STYLE_METRONOME:
            // steady as a clock on the beat, stiff off it
            b->sd *= 0.85f;
            b->drift_sd *= 0.5f;
            b->lapse *= 1.1f;
            break;
        case STYLE_SHOWOFF:
            // a loose, lively feel; bored by plain grooves, rushes the busy bits
            b->sd *= 0.85f;
            b->bias = -0.003f;
            b->lapse *= 1.1f;
            b->drift_sd *= 1.2f;
            break;
        case STYLE_DRAGGER:
            // relaxed and accurate, but sits behind the beat, more so as the tempo climbs
            b->sd *= 0.78f;
            b->bias = 0.004f;
            b->drift_sd *= 1.1f;
            break;
    }
}

void brain_missed(Brain* b) { b->shaky = 2 + rng_int(&b->rng, 3); }

float brain_error(Brain* b, const Note* n, float bpm, bool dense, bool* skip, bool* wrong) {
    Rng* r = &b->rng;
    bool solo = (n->flags & NF_SOLO) != 0;
    // the tempo sense wanders and comes back (an ar(1) walk)
    b->drift = b->drift * 0.9f + b->drift_sd * gauss(r) * 0.45f;
    float sd = b->sd, bias = b->bias, lapse = b->lapse, wr = b->wrong;
    // syncopation: a hit on an off 16th
    float q = n->beat * 4;
    bool off = ((int)lrintf(q) & 1) != 0;
    switch (b->style) {
        case STYLE_METRONOME:
            if (off) { sd *= 1.2f; bias += 0.003f; wr *= 1.4f; }
            break;
        case STYLE_SHOWOFF:
            if (solo) { sd *= 0.65f; lapse *= 0.35f; wr *= 0.8f; }
            if (off) sd *= 0.7f;
            if (dense || n->kind == NT_ROLL) bias -= 0.012f;
            break;
        case STYLE_DRAGGER:
            bias += 0.0001f * (bpm - 96);
            if (dense) bias += 0.002f;
            break;
        default: break;
    }
    if (b->shaky > 0) {
        b->shaky--;
        sd *= 1.6f;
        if (b->style == STYLE_DRAGGER) bias += 0.01f;
    }
    // lapses come in little runs: attention drifts for a couple of notes
    if (b->lapse_run > 0) {
        b->lapse_run--;
        *skip = rng_f(r) < 0.6f;
    } else if (rng_f(r) < lapse) {
        b->lapse_run = rng_int(r, 3);
        *skip = true;
    } else {
        *skip = false;
    }
    *wrong = dense && rng_f(r) < wr * 2.5f ? true : rng_f(r) < wr * 0.4f;
    float e = bias + b->drift + sd * gauss(r);
    // the odd flam lands well off
    if (rng_f(r) < 0.025f) e += (rng_f(r) < 0.5f ? -1 : 1) * sd * 2.5f;
    return e;
}
