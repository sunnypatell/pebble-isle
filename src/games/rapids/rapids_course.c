// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the river: twelve courses assembled from handcrafted segments, the flow field that carries
// the rafts, and the racing lines the cpu crews read
#include "rapids.h"
#include "../../core/world.h"

Course g_crs;
float g_crs_heading;

enum {
    SEG_START, SEG_RUN, SEG_BEND, SEG_CHUTE, SEG_GARDEN, SEG_DROP, SEG_STAIRS, SEG_SPLIT,
    SEG_NARROWS, SEG_CAVE, SEG_POOL, SEG_LOGS, SEG_WAVES, SEG_FINISH, SEG_ESTUARY
};

typedef struct { u8 kind, theme; s8 dir; u8 len; float p0; u8 var; } SegDef;
typedef struct {
    const char* name;
    const char* note;
    u8 tod;
    float bronze, silver, gold;
    SegDef seg[14];
} CourseDef;

#define S(k, th, dir, len, p0, var) {k, th, dir, len, p0, var}
#define END {0, 0, 0, 0, 0, 0}

// escalating: the first ones teach one idea each, the last ones string everything together
static const CourseDef COURSES[N_COURSES] = {
    {"Falls Pool", "A gentle first run from the plunge pool.", TIME_MORNING, 69, 61, 57,
     {S(SEG_START, TH_FALLS, 1, 30, 0, 0), S(SEG_RUN, TH_CANYON, 1, 46, 0, 0), S(SEG_BEND, TH_CANYON, -1, 46, 70, 0),
      S(SEG_CHUTE, TH_CANYON, 1, 34, 0, 0), S(SEG_POOL, TH_CANYON, 1, 30, 0, 0), S(SEG_GARDEN, TH_CANYON, 1, 42, 0, 0),
      S(SEG_BEND, TH_CANYON, 1, 40, 60, 1), S(SEG_RUN, TH_CANYON, -1, 36, 0, 1), S(SEG_FINISH, TH_CANYON, 1, 34, 0, 0), END}},
    {"Fern Gully", "Mossy banks, eddies and the first logs.", TIME_MORNING, 75, 67, 61,
     {S(SEG_START, TH_FALLS, -1, 30, 0, 1), S(SEG_BEND, TH_FOREST, 1, 42, 75, 0), S(SEG_LOGS, TH_FOREST, 1, 46, 0, 0),
      S(SEG_GARDEN, TH_FOREST, -1, 42, 0, 1), S(SEG_BEND, TH_FOREST, -1, 40, 65, 0), S(SEG_POOL, TH_FOREST, 1, 30, 0, 1),
      S(SEG_WAVES, TH_FOREST, 1, 34, 0, 0), S(SEG_RUN, TH_FOREST, 1, 38, 0, 1), S(SEG_BEND, TH_FOREST, -1, 42, 70, 1),
      S(SEG_FINISH, TH_FOREST, 1, 34, 0, 0), END}},
    {"Red Canyon", "Sandstone walls and a first ledge drop.", TIME_DAY, 75, 68, 62,
     {S(SEG_START, TH_FALLS, 1, 30, 0, 0), S(SEG_NARROWS, TH_CANYON, 1, 40, 0, 0), S(SEG_BEND, TH_CANYON, -1, 40, 80, 1),
      S(SEG_DROP, TH_CANYON, 1, 34, 1.7f, 0), S(SEG_GARDEN, TH_CANYON, 1, 42, 0, 2), S(SEG_BEND, TH_CANYON, 1, 40, 70, 0),
      S(SEG_CHUTE, TH_CANYON, -1, 34, 0, 1), S(SEG_RUN, TH_CANYON, 1, 40, 0, 0), S(SEG_GARDEN, TH_CANYON, -1, 40, 0, 1),
      S(SEG_FINISH, TH_CANYON, 1, 34, 0, 0), END}},
    {"Mossy Bends", "Tight bends, low branches, a choice of channels.", TIME_GOLDEN, 80, 66, 63,
     {S(SEG_START, TH_FALLS, -1, 30, 0, 1), S(SEG_BEND, TH_FOREST, 1, 38, 85, 0), S(SEG_BEND, TH_FOREST, -1, 38, 85, 1),
      S(SEG_LOGS, TH_FOREST, -1, 46, 0, 1), S(SEG_BEND, TH_FOREST, 1, 38, 70, 0), S(SEG_SPLIT, TH_FOREST, 1, 66, 0, 0),
      S(SEG_BEND, TH_FOREST, -1, 38, 60, 1), S(SEG_LOGS, TH_FOREST, 1, 44, 0, 0), S(SEG_FINISH, TH_FOREST, 1, 34, 0, 0), END}},
    {"The Staircase", "Three ledges in a row: stroke at every lip.", TIME_DAY, 76, 71, 68,
     {S(SEG_START, TH_FALLS, 1, 30, 0, 0), S(SEG_RUN, TH_STAIRS, -1, 36, 0, 1), S(SEG_STAIRS, TH_STAIRS, 1, 66, 1.3f, 0),
      S(SEG_POOL, TH_STAIRS, -1, 28, 0, 0), S(SEG_DROP, TH_STAIRS, -1, 34, 2.3f, 1), S(SEG_GARDEN, TH_STAIRS, 1, 40, 0, 0),
      S(SEG_CHUTE, TH_STAIRS, 1, 34, 0, 1), S(SEG_BEND, TH_STAIRS, -1, 40, 60, 0), S(SEG_FINISH, TH_STAIRS, 1, 34, 0, 0), END}},
    {"Echo Cave", "Into the mountain, under shafts of light.", TIME_DAY, 83, 74, 71,
     {S(SEG_START, TH_FALLS, -1, 30, 0, 1), S(SEG_BEND, TH_CANYON, 1, 40, 60, 0), S(SEG_CAVE, TH_CAVE, 1, 60, 0, 0),
      S(SEG_POOL, TH_CANYON, 1, 28, 0, 1), S(SEG_CAVE, TH_CAVE, -1, 56, 0, 1), S(SEG_CHUTE, TH_CANYON, 1, 34, 0, 0),
      S(SEG_BEND, TH_CANYON, -1, 42, 70, 1), S(SEG_GARDEN, TH_CANYON, 1, 40, 0, 0), S(SEG_RUN, TH_CANYON, 1, 36, 0, 0),
      S(SEG_FINISH, TH_CANYON, 1, 34, 0, 0), END}},
    {"Split Rock", "Two islands, two choices: fast and rocky or slow with gates.", TIME_GOLDEN, 82, 61, 56,
     {S(SEG_START, TH_FALLS, 1, 30, 0, 0), S(SEG_RUN, TH_CANYON, 1, 34, 0, 0), S(SEG_SPLIT, TH_CANYON, 1, 66, 0, 0),
      S(SEG_BEND, TH_FOREST, 1, 40, 70, 1), S(SEG_SPLIT, TH_FOREST, -1, 66, 0, 1), S(SEG_WAVES, TH_FOREST, 1, 34, 0, 1),
      S(SEG_BEND, TH_FOREST, -1, 40, 65, 0), S(SEG_FINISH, TH_FOREST, 1, 34, 0, 0), END}},
    {"Boulder Garden", "Read the rocks: eddies to rest in, pillows to ride.", TIME_MORNING, 79, 71, 64,
     {S(SEG_START, TH_FALLS, -1, 30, 0, 1), S(SEG_GARDEN, TH_CANYON, 1, 44, 0, 0), S(SEG_BEND, TH_CANYON, 1, 40, 60, 0),
      S(SEG_GARDEN, TH_CANYON, -1, 44, 0, 2), S(SEG_DROP, TH_CANYON, 1, 32, 1.8f, 1), S(SEG_GARDEN, TH_CANYON, -1, 44, 0, 1),
      S(SEG_RUN, TH_CANYON, 1, 38, 0, 0), S(SEG_FINISH, TH_CANYON, 1, 34, 0, 0), END}},
    {"The Narrows", "Fast water between sheer walls.", TIME_DAY, 74, 65, 62,
     {S(SEG_START, TH_FALLS, 1, 30, 0, 0), S(SEG_NARROWS, TH_CANYON, 1, 44, 0, 0), S(SEG_WAVES, TH_CANYON, 1, 36, 0, 0),
      S(SEG_BEND, TH_CANYON, -1, 40, 85, 1), S(SEG_NARROWS, TH_CANYON, -1, 44, 0, 1), S(SEG_CHUTE, TH_CANYON, 1, 34, 0, 1),
      S(SEG_NARROWS, TH_CANYON, 1, 44, 0, 0), S(SEG_BEND, TH_CANYON, 1, 40, 75, 0), S(SEG_WAVES, TH_CANYON, -1, 36, 0, 1),
      S(SEG_NARROWS, TH_CANYON, -1, 44, 0, 1), S(SEG_RUN, TH_CANYON, 1, 36, 0, 1), S(SEG_FINISH, TH_CANYON, 1, 34, 0, 0), END}},
    {"Thunder Steps", "Big drops, a dark cave and a wave train.", TIME_SUNSET, 68, 61, 55,
     {S(SEG_START, TH_FALLS, -1, 30, 0, 1), S(SEG_STAIRS, TH_STAIRS, 1, 66, 1.6f, 1), S(SEG_CAVE, TH_CAVE, -1, 56, 0, 0),
      S(SEG_DROP, TH_STAIRS, 1, 34, 2.8f, 0), S(SEG_WAVES, TH_STAIRS, -1, 38, 0, 1), S(SEG_GARDEN, TH_STAIRS, 1, 40, 0, 1),
      S(SEG_DROP, TH_STAIRS, -1, 32, 2.0f, 1), S(SEG_FINISH, TH_STAIRS, 1, 34, 0, 0), END}},
    {"Lagoon Run", "Through the forest and out to the open lagoon.", TIME_GOLDEN, 76, 67, 62,
     {S(SEG_START, TH_FALLS, 1, 30, 0, 0), S(SEG_BEND, TH_FOREST, -1, 40, 70, 0), S(SEG_LOGS, TH_FOREST, 1, 46, 0, 0),
      S(SEG_SPLIT, TH_FOREST, -1, 66, 0, 0), S(SEG_WAVES, TH_FOREST, 1, 34, 0, 0), S(SEG_BEND, TH_FOREST, 1, 40, 60, 1),
      S(SEG_GARDEN, TH_FOREST, -1, 40, 0, 2), S(SEG_POOL, TH_ESTUARY, 1, 30, 0, 1), S(SEG_ESTUARY, TH_ESTUARY, 1, 50, 0, 0), END}},
    {"Source to Sea", "The whole river, from the falls to the lagoon.", TIME_GOLDEN, 85, 76, 72,
     {S(SEG_START, TH_FALLS, 1, 30, 0, 0), S(SEG_NARROWS, TH_CANYON, -1, 40, 0, 0), S(SEG_DROP, TH_CANYON, 1, 32, 1.9f, 0),
      S(SEG_CAVE, TH_CAVE, 1, 54, 0, 1), S(SEG_STAIRS, TH_STAIRS, -1, 66, 1.3f, 0), S(SEG_LOGS, TH_FOREST, 1, 44, 0, 1),
      S(SEG_SPLIT, TH_FOREST, 1, 66, 0, 1), S(SEG_WAVES, TH_FOREST, -1, 32, 0, 0), S(SEG_BEND, TH_FOREST, 1, 42, 70, 0),
      S(SEG_ESTUARY, TH_ESTUARY, 1, 50, 0, 0), END}},
};

const char* crs_name(int id) { return COURSES[clampi(id, 0, N_COURSES - 1)].name; }
int crs_tod(int id) { return COURSES[clampi(id, 0, N_COURSES - 1)].tod; }
const char* crs_note(int id) { return COURSES[clampi(id, 0, N_COURSES - 1)].note; }
float crs_target(int id, int medal) {
    const CourseDef* c = &COURSES[clampi(id, 0, N_COURSES - 1)];
    return medal >= 2 ? c->gold : medal == 1 ? c->silver : c->bronze;
}

// ---------------------------------------------------------------- noise

static float hash1(int i) {
    u32 x = (u32)i * 0x9e3779b1u + 0x7f4a7c15u;
    x ^= x >> 15; x *= 0x2c1b3c6du; x ^= x >> 12; x *= 0x297a2d39u; x ^= x >> 15;
    return (x & 0xffffff) / 16777215.0f;
}
static float noise1(float t) {
    int k = (int)floorf(t);
    float f = t - k;
    f = f * f * (3 - 2 * f);
    return lerpf(hash1(k), hash1(k + 1), f) * 2 - 1;
}

// ---------------------------------------------------------------- generation

typedef struct { float kappa, hw, speed, grad, rough, cave; } Gen;

static float s_seg_s0;
static int s_seg_dir;

static void add_rock(float u, float d, float r, float h, int kind) {
    Course* C = &g_crs;
    if (C->nrock >= MAX_ROCKS) return;
    Rock* k = &C->rock[C->nrock++];
    k->s = s_seg_s0 + u;
    k->d = d * s_seg_dir;
    k->r = r;
    k->h = h;
    k->kind = (u8)kind;
}
static void add_gate(float u, float d, float hw) {
    Course* C = &g_crs;
    if (C->ngate >= MAX_GATES) return;
    Gate* g = &C->gate[C->ngate++];
    g->s = s_seg_s0 + u;
    g->d = d * s_seg_dir;
    g->hw = hw;
}
static void add_drop(float u, float h, float tongue, float thw) {
    Course* C = &g_crs;
    if (C->ndrop >= MAX_DROPS) return;
    Drop* p = &C->drop[C->ndrop++];
    p->s = s_seg_s0 + u;
    p->h = h;
    p->tongue_d = tongue * s_seg_dir;
    p->tongue_hw = thw;
}
static void add_waves(float u0, float u1, float amp, float len) {
    Course* C = &g_crs;
    if (C->nwave >= MAX_WAVES) return;
    Waves* w = &C->wave[C->nwave++];
    w->s0 = s_seg_s0 + u0;
    w->s1 = s_seg_s0 + u1;
    w->amp = amp;
    w->len = len;
}
// a log reaching from one bank: d_root is past the bank, d_tip inside the channel
static void add_log(float u, float d_root, float d_tip, float skew) {
    Course* C = &g_crs;
    if (C->nlog >= MAX_LOGS) return;
    Log* l = &C->log[C->nlog++];
    l->x0 = s_seg_s0 + u;                 // stored in course space until resolve
    l->z0 = d_root * s_seg_dir;
    l->x1 = s_seg_s0 + u + skew;
    l->z1 = d_tip * s_seg_dir;
    l->r = 0.32f;
}
static void add_branch(float u, float d0, float d1) {
    Course* C = &g_crs;
    if (C->nbranch >= MAX_BRANCHES) return;
    Branch* b = &C->branch[C->nbranch++];
    b->s = s_seg_s0 + u;
    float a = d0 * s_seg_dir, c = d1 * s_seg_dir;
    b->d0 = minf(a, c);
    b->d1 = maxf(a, c);
}
static void add_island(float u0, float u1, float d, float r, float fl, float fr) {
    Course* C = &g_crs;
    if (C->nisland >= MAX_ISLANDS) return;
    Island* is = &C->island[C->nisland++];
    is->s0 = s_seg_s0 + u0;
    is->s1 = s_seg_s0 + u1;
    is->d = d * s_seg_dir;
    is->r = r;
    // fl is the left channel, so mirroring swaps which side is fast
    is->fl = s_seg_dir > 0 ? fl : fr;
    is->fr = s_seg_dir > 0 ? fr : fl;
}
static void add_eddy(float u, float d, float r, float str) {
    Course* C = &g_crs;
    if (C->neddy >= MAX_EDDIES) return;
    Eddy* e = &C->eddy[C->neddy++];
    e->x = s_seg_s0 + u;
    e->z = d * s_seg_dir;
    e->r = r;
    // eddies on the left bank turn clockwise seen from above when the current runs past their right side
    e->spin = (d * s_seg_dir) > 0 ? 1.0f : -1.0f;
    e->str = str;
}
static void add_shaft(float u, float d, float r) {
    Course* C = &g_crs;
    if (C->nshaft >= MAX_SHAFTS) return;
    Shaft* sh = &C->shaft[C->nshaft++];
    sh->x = s_seg_s0 + u;
    sh->z = d * s_seg_dir;
    sh->r = r;
}

static float bend_kappa(float u, float len, float deg, int dir) {
    float total = deg * PI_F / 180.0f;
    float a = total * PI_F / (2.0f * len);
    return dir * a * sinf(PI_F * u / len);
}

// per-sample shape of a segment kind
static void seg_shape(const SegDef* sd, float u, Gen* g) {
    float L = sd->len, k = u / L;
    int dir = sd->dir ? sd->dir : 1;
    memset(g, 0, sizeof *g);
    g->hw = 6.0f;
    g->speed = 3.8f;
    g->grad = 0.035f;
    switch (sd->kind) {
        case SEG_START:
            g->hw = lerpf(9.5f, 6.2f, smoothstep(0.25f, 1.0f, k));
            g->speed = lerpf(0.9f, 3.4f, smoothstep(0.2f, 1.0f, k));
            g->grad = 0.012f;
            g->kappa = dir * 0.010f * sinf(PI_F * k);
            g->rough = 0.15f + 0.4f * (1 - smoothstep(0.0f, 0.25f, k));   // churn under the falls
            break;
        case SEG_RUN:
            g->kappa = dir * 0.014f * sinf(TAU_F * k);
            g->hw = 6.0f;
            g->speed = 3.9f;
            g->rough = 0.25f;
            break;
        case SEG_BEND:
            g->kappa = bend_kappa(u, L, sd->p0, dir);
            g->hw = 6.4f;
            g->speed = 4.1f;
            g->grad = 0.035f;
            g->rough = 0.3f;
            break;
        case SEG_CHUTE:
            g->hw = lerpf(6.0f, 4.0f, smoothstep(0.0f, 0.4f, k)) + 1.0f * smoothstep(0.8f, 1.0f, k);
            g->speed = lerpf(4.0f, 6.0f, smoothstep(0.0f, 0.45f, k));
            g->grad = 0.06f;
            g->kappa = dir * 0.01f * sinf(PI_F * k);
            g->rough = 0.35f + 0.5f * smoothstep(0.25f, 0.5f, k) * (1 - smoothstep(0.85f, 1.0f, k));
            break;
        case SEG_GARDEN:
            g->hw = 7.8f;
            g->speed = 3.7f;
            g->grad = 0.045f;
            g->kappa = dir * 0.008f * sinf(TAU_F * k);
            g->rough = 0.45f;
            break;
        case SEG_DROP:
            g->hw = 6.3f;
            g->speed = 3.8f;
            g->grad = 0.03f;
            g->rough = 0.3f + 0.6f * expf(-fabsf(k - 0.47f) * 9.0f);
            break;
        case SEG_STAIRS:
            g->hw = 6.6f;
            g->speed = 3.2f;
            g->grad = 0.02f;
            g->kappa = dir * 0.012f * sinf(TAU_F * k);
            g->rough = 0.3f + 0.6f * (expf(-fabsf(k - 0.22f) * 14) + expf(-fabsf(k - 0.52f) * 14) + expf(-fabsf(k - 0.82f) * 14));
            break;
        case SEG_SPLIT:
            g->hw = 6.2f + 5.0f * smoothstep(0.06f, 0.24f, k) * (1 - smoothstep(0.8f, 0.96f, k));
            g->speed = 3.9f;
            g->grad = 0.04f;
            g->kappa = dir * 0.008f * sinf(TAU_F * k);
            g->rough = 0.4f;
            break;
        case SEG_NARROWS:
            g->hw = 4.0f + 0.4f * sinf(k * 9.0f);
            g->speed = 5.9f;
            g->grad = 0.07f;
            g->kappa = dir * 0.022f * sinf(TAU_F * k);
            g->rough = 0.6f;
            break;
        case SEG_CAVE:
            g->hw = 5.2f;
            g->speed = 4.0f;
            g->grad = 0.04f;
            g->kappa = dir * 0.018f * sinf(TAU_F * k);
            g->rough = 0.3f;
            g->cave = smoothstep(0.0f, 0.1f, k) * (1 - smoothstep(0.9f, 1.0f, k));
            break;
        case SEG_POOL:
            g->hw = 8.6f;
            g->speed = 2.0f;
            g->grad = 0.008f;
            g->kappa = dir * 0.01f * sinf(PI_F * k);
            g->rough = 0.02f;
            break;
        case SEG_LOGS:
            g->hw = 6.5f;
            g->speed = 3.8f;
            g->grad = 0.035f;
            g->kappa = dir * 0.016f * sinf(TAU_F * k);
            g->rough = 0.25f;
            break;
        case SEG_WAVES:
            g->hw = 5.4f;
            g->speed = 5.2f;
            g->grad = 0.05f;
            g->kappa = dir * 0.01f * sinf(PI_F * k);
            g->rough = 0.5f + 0.4f * smoothstep(0.1f, 0.25f, k) * (1 - smoothstep(0.8f, 0.95f, k));
            break;
        case SEG_FINISH:
            g->hw = lerpf(6.2f, 9.0f, smoothstep(0.2f, 0.8f, k));
            g->speed = lerpf(3.4f, 2.0f, smoothstep(0.3f, 0.9f, k));
            g->grad = 0.012f;
            g->kappa = dir * 0.006f * sinf(PI_F * k);
            g->rough = 0.12f;
            break;
        case SEG_ESTUARY:
            g->hw = lerpf(7.0f, 15.0f, smoothstep(0.1f, 0.9f, k));
            g->speed = lerpf(3.0f, 1.8f, smoothstep(0.2f, 0.9f, k));
            g->grad = 0.01f;
            g->kappa = dir * 0.008f * sinf(PI_F * k);
            g->rough = 0.08f;
            break;
    }
}

// the hand-placed features of a segment, in segment space (u along, d across, mirrored by dir)
static void seg_features(const SegDef* sd) {
    float L = sd->len;
    int v = sd->var;
    switch (sd->kind) {
        case SEG_START:
            add_rock(3, 8.0f, 1.6f, 1.1f, 0);
            add_rock(5, -8.3f, 1.8f, 1.4f, 0);
            add_rock(8, 8.8f, 1.1f, 0.6f, 1);
            add_rock(21, 5.4f, 0.9f, 0.5f, 0);
            add_rock(25, -5.2f, 0.8f, 0.45f, 1);
            add_eddy(23, -4.4f, 1.8f, 0.6f);
            break;
        case SEG_RUN:
            add_rock(0.3f * L, 4.5f, 0.85f, 0.55f, 0);
            add_rock(0.72f * L, -4.4f, 0.95f, 0.6f, 0);
            add_rock(0.55f * L, v ? -0.6f : 0.9f, 0.7f, 0.4f, 1);
            add_gate(0.4f * L, v ? 2.2f : -2.0f, 1.6f);
            add_eddy(0.36f * L, 4.6f, 1.6f, 0.5f);
            break;
        case SEG_BEND: {
            // the gate sits in the slow water inside the bend, so collecting it costs time
            float in = sd->dir >= 0 ? 1.0f : -1.0f;
            add_rock(0.42f * L, 4.6f * in, 1.15f, 0.8f, 0);
            add_eddy(0.6f * L, 4.2f * in, 2.1f, 0.85f);
            add_rock(0.78f * L, -4.9f * in, 0.8f, 0.5f, 1);
            if (v) add_rock(0.2f * L, -1.2f * in, 0.75f, 0.35f, 0);
            add_gate(0.55f * L, (v ? 1.2f : 2.4f) * in, 1.5f);
            break;
        }
        case SEG_CHUTE:
            add_rock(0.16f * L, 3.9f, 1.0f, 0.7f, 0);
            add_rock(0.18f * L, -4.0f, 1.1f, 0.8f, 0);
            add_rock(0.88f * L, v ? -3.4f : 3.6f, 0.8f, 0.5f, 1);
            add_waves(0.35f * L, 0.82f * L, 0.32f, 3.2f);
            add_gate(0.62f * L, 0.0f, 1.4f);
            break;
        case SEG_GARDEN: {
            static const float G[3][12][4] = {
                {{0.18f, -4.8f, 0.95f, 0.6f}, {0.2f, -0.9f, 1.15f, 0.8f}, {0.17f, 3.6f, 0.85f, 0.5f}, {0.4f, -3.0f, 0.9f, 0.6f},
                 {0.42f, 1.5f, 1.0f, 0.7f}, {0.39f, 5.6f, 0.8f, 0.4f}, {0.62f, -5.4f, 0.85f, 0.5f}, {0.64f, -0.5f, 1.05f, 0.75f},
                 {0.61f, 3.8f, 0.9f, 0.55f}, {0.84f, -2.4f, 0.95f, 0.6f}, {0.86f, 2.3f, 0.8f, 0.45f}, {0, 0, 0, 0}},
                {{0.16f, -2.5f, 1.2f, 0.9f}, {0.2f, 2.8f, 0.9f, 0.55f}, {0.36f, 5.2f, 1.0f, 0.6f}, {0.38f, -0.2f, 0.85f, 0.45f},
                 {0.4f, -5.0f, 0.9f, 0.5f}, {0.58f, 2.0f, 1.15f, 0.8f}, {0.6f, -3.2f, 0.8f, 0.45f}, {0.78f, -0.8f, 1.0f, 0.65f},
                 {0.8f, 4.4f, 0.85f, 0.5f}, {0.82f, -5.5f, 0.7f, 0.4f}, {0, 0, 0, 0}, {0, 0, 0, 0}},
                {{0.14f, -3.8f, 0.8f, 0.5f}, {0.15f, 0.6f, 0.75f, 0.4f}, {0.16f, 4.8f, 0.8f, 0.45f}, {0.3f, -1.6f, 0.9f, 0.6f},
                 {0.32f, 2.9f, 0.85f, 0.55f}, {0.46f, -4.6f, 0.95f, 0.6f}, {0.48f, 0.4f, 1.1f, 0.8f}, {0.5f, 5.2f, 0.7f, 0.4f},
                 {0.66f, -2.2f, 0.8f, 0.5f}, {0.67f, 3.0f, 0.95f, 0.65f}, {0.84f, -4.0f, 0.85f, 0.5f}, {0.85f, 1.4f, 0.8f, 0.5f}},
            };
            for (int i = 0; i < 12; i++) {
                const float* r = G[v % 3][i];
                if (r[2] <= 0) continue;
                add_rock(r[0] * L, r[1], r[2], r[3], i & 1);
            }
            static const float GG[3][2] = {{0.52f, -4.9f}, {0.5f, 4.9f}, {0.58f, -0.9f}};
            add_gate(GG[v % 3][0] * L, GG[v % 3][1], 1.25f);
            break;
        }
        case SEG_DROP: {
            float tongue = v ? -1.6f : 1.4f, lip = 0.47f * L;
            add_drop(lip, sd->p0, tongue, 1.5f);
            // ledge rocks along the lip leave the tongue as the clean way down
            for (int i = -3; i <= 3; i++) {
                float d = tongue + i * 1.9f;
                if (i == 0 || fabsf(d) > 6.0f) continue;
                add_rock(lip - 0.35f, d + (i > 0 ? 0.5f : -0.5f), 0.7f + 0.1f * (i & 1), 0.2f, 1);
            }
            add_rock(0.2f * L, -tongue * 2.4f, 0.9f, 0.6f, 0);
            add_gate(0.74f * L, -tongue * 1.6f, 1.4f);
            add_eddy(0.82f * L, tongue > 0 ? -4.6f : 4.6f, 1.7f, 0.6f);
            break;
        }
        case SEG_STAIRS: {
            static const float LIP[3] = {0.22f, 0.52f, 0.82f};
            for (int j = 0; j < 3; j++) {
                float tongue = ((j + v) & 1) ? -1.8f : 1.8f, lip = LIP[j] * L;
                add_drop(lip, sd->p0 * (j == 2 ? 1.2f : 1.0f), tongue, 1.4f);
                for (int i = -3; i <= 3; i++) {
                    float d = tongue + i * 2.0f;
                    if (i == 0 || fabsf(d) > 6.2f) continue;
                    add_rock(lip - 0.3f, d + (i > 0 ? 0.45f : -0.45f), 0.68f, 0.2f, 1);
                }
            }
            add_gate(0.67f * L, v ? 2.4f : -2.4f, 1.4f);
            add_eddy(0.36f * L, v ? -4.8f : 4.8f, 1.6f, 0.5f);
            break;
        }
        case SEG_SPLIT:
            // left channel: narrow, fast and rocky. right channel: wide, slower, two gates
            add_island(0.24f * L, 0.8f * L, 0.0f, 3.1f, 1.28f, 0.82f);
            add_rock(0.36f * L, 6.2f, 0.75f, 0.45f, 0);
            add_rock(0.5f * L, 5.3f, 0.8f, 0.5f, 1);
            add_rock(0.64f * L, 6.6f, 0.7f, 0.4f, 0);
            add_gate(0.4f * L, -6.8f, 1.5f);
            add_gate(0.66f * L, -6.3f, 1.5f);
            add_rock(0.12f * L, v ? 3.4f : -3.4f, 0.8f, 0.5f, 0);
            add_eddy(0.86f * L, 0.0f, 1.8f, 0.7f);
            break;
        case SEG_NARROWS:
            add_rock(0.25f * L, 3.4f, 0.75f, 0.6f, 2);
            add_rock(0.55f * L, -3.3f, 0.8f, 0.7f, 2);
            add_rock(0.8f * L, 3.2f, 0.7f, 0.5f, 2);
            add_waves(0.1f * L, 0.45f * L, 0.24f, 2.8f);
            add_gate(0.42f * L, v ? -1.4f : 1.4f, 1.2f);
            break;
        case SEG_CAVE:
            add_shaft(0.3f * L, 1.0f, 2.6f);
            add_shaft(0.7f * L, -1.6f, 2.2f);
            add_rock(0.18f * L, -4.0f, 0.9f, 0.9f, 2);
            add_rock(0.5f * L, 3.9f, 1.0f, 1.0f, 2);
            add_rock(0.84f * L, -3.6f, 0.8f, 0.8f, 2);
            add_gate(0.3f * L, 1.0f, 1.4f);
            add_eddy(0.54f * L, 3.6f, 1.6f, 0.6f);
            break;
        case SEG_POOL:
            add_gate(0.5f * L, v ? -3.4f : 3.4f, 1.6f);
            add_rock(0.75f * L, v ? 6.6f : -6.6f, 1.3f, 0.8f, 0);
            add_eddy(0.25f * L, v ? 5.5f : -5.5f, 2.6f, 0.4f);
            break;
        case SEG_LOGS:
            add_log(0.24f * L, 8.5f, 2.6f, 1.2f);
            add_log(0.56f * L, -8.6f, -2.4f, -1.0f);
            add_branch(0.4f * L, 1.4f, 7.0f);
            add_branch(0.78f * L, -1.0f, -7.0f);
            add_gate(0.66f * L, v ? 2.6f : -0.4f, 1.4f);
            add_rock(0.86f * L, 4.2f, 0.85f, 0.5f, 0);
            add_eddy(0.32f * L, 4.6f, 1.6f, 0.5f);
            break;
        case SEG_WAVES:
            add_waves(0.15f * L, 0.85f * L, 0.48f, 3.6f);
            add_gate(0.5f * L, v ? -2.0f : 2.0f, 1.3f);
            add_rock(0.92f * L, -3.6f, 0.8f, 0.5f, 0);
            break;
        case SEG_FINISH:
        case SEG_ESTUARY:
            add_rock(0.2f * L, 5.6f, 0.8f, 0.45f, 0);
            break;
    }
}

static float theme_wall(int theme, float s, int side) {
    float n = noise1(s * 0.045f + side * 17.3f), m = noise1(s * 0.11f + side * 5.1f);
    switch (theme) {
        case TH_FALLS: return 16.0f + 3.0f * n + 1.0f * m;
        case TH_CANYON: return 13.0f + 3.5f * n + 1.2f * m;
        case TH_FOREST: return 3.4f + 1.4f * n + 0.5f * m;
        case TH_CAVE: return 12.5f + 1.5f * n;
        case TH_STAIRS: return 8.0f + 2.5f * n + 0.8f * m;
        default: return 1.0f + 0.4f * n;
    }
}

static void resolve_point(float s, float d, float* x, float* z, float* y) {
    V3 p = crs_point(s, d);
    *x = p.x;
    *z = p.z;
    if (y) *y = p.y;
}

static void build_lines(void);

void crs_build(int id) {
    Course* C = &g_crs;
    memset(C, 0, sizeof *C);
    id = clampi(id, 0, N_COURSES - 1);
    const CourseDef* def = &COURSES[id];
    C->id = id;
    C->name = def->name;
    C->note = def->note;
    C->tod = def->tod;
    C->bronze = def->bronze;
    C->silver = def->silver;
    C->gold = def->gold;
    float x = 0, z = 0, y = 0, th = g_crs_heading, hw = 9.5f, sp = 1.0f, wall[2] = {16, 16}, tau = 0;
    int theme_prev = def->seg[0].theme;
    int n = 0;
    for (int si = 0; si < 14 && def->seg[si].len; si++) {
        const SegDef* sd = &def->seg[si];
        s_seg_s0 = (float)n * CDS;
        s_seg_dir = sd->dir ? sd->dir : 1;
        for (int u = 0; u < sd->len && n < MAX_SAMPLES - 30; u++) {
            Gen g;
            seg_shape(sd, (float)u, &g);
            hw += (g.hw - hw) * 0.14f;
            sp += (g.speed - sp) * 0.12f;
            CSample* c = &C->smp[n];
            float s = n * CDS;
            // themes blend over the first metres of a segment so walls never step
            float tk = smoothstep(0.0f, 10.0f, (float)u);
            int th_now = sd->theme;
            for (int k = 0; k < 2; k++) {
                float wt = lerpf(theme_wall(theme_prev, s, k), theme_wall(th_now, s, k), tk);
                wall[k] += (wt - wall[k]) * 0.2f;
            }
            c->x = x; c->z = z; c->y = y; c->th = th;
            c->tx = sinf(th); c->tz = cosf(th);
            c->hw = hw; c->speed = sp; c->curv = g.kappa;
            c->rough = g.rough;
            c->tau = tau;
            c->depth = 1.2f + 0.08f * hw + (sp < 2.5f ? 0.8f : 0);
            c->wall[0] = wall[0]; c->wall[1] = wall[1];
            c->cave = g.cave;
            c->theme = (u8)(tk < 0.5f ? theme_prev : th_now);
            th += g.kappa * CDS;
            x += sinf(th) * CDS;
            z += cosf(th) * CDS;
            y -= g.grad * CDS;
            tau += CDS / maxf(sp, 0.6f);
            n++;
        }
        C->n = n;
        seg_features(sd);
        if (sd->kind == SEG_START) C->start_s = s_seg_s0 + 13.0f;
        if (sd->kind == SEG_FINISH) C->finish_s = s_seg_s0 + 0.5f * sd->len;
        if (sd->kind == SEG_ESTUARY) { C->finish_s = s_seg_s0 + 0.55f * sd->len; C->estuary = true; }
        theme_prev = sd->theme;
    }
    // quiet water past the finish that bends out of sight, so the river never ends in view
    for (int u = 0; u < 50 && n < MAX_SAMPLES; u++, n++) {
        CSample* c = &C->smp[n];
        *c = C->smp[n - 1];
        c->curv = C->estuary ? 0.0f : 0.03f * smoothstep(4.0f, 14.0f, (float)u);
        c->th += c->curv * CDS;
        c->tx = sinf(c->th);
        c->tz = cosf(c->th);
        c->x += c->tx * CDS;
        c->z += c->tz * CDS;
        c->y -= 0.008f;
        c->tau += CDS / maxf(c->speed, 0.6f);
        c->rough *= 0.9f;
        if (C->estuary) c->hw = minf(c->hw + 0.35f, 22.0f);
    }
    C->n = n;
    // drops step the surface down between the lip sample and the next one
    for (int i = 0; i < C->ndrop; i++) {
        int k = (int)(C->drop[i].s / CDS) + 1;
        for (int j = k; j < n; j++) C->smp[j].y -= C->drop[i].h;
        C->drop[i].s = (k - 1) * CDS + 0.5f * CDS;
    }
    // the finish sits at the course's base level: sea level for the lagoon runs
    float base = C->estuary ? 0.32f : 2.0f;
    int fi = clampi((int)(C->finish_s / CDS), 0, n - 1);
    float shift = base - C->smp[fi].y;
    for (int i = 0; i < n; i++) C->smp[i].y += shift;
    if (C->estuary) {
        // the last stretch eases down to the lagoon and stays there
        for (int i = fi; i < n; i++) C->smp[i].y = maxf(0.32f - (i - fi) * 0.004f, 0.05f);
    }
    // resolve features into world space
    for (int i = 0; i < C->nrock; i++) {
        Rock* k = &C->rock[i];
        resolve_point(k->s, k->d, &k->x, &k->z, NULL);
    }
    // keep rocks sorted along the river for the flow queries
    for (int i = 1; i < C->nrock; i++) {
        Rock t = C->rock[i];
        int j = i - 1;
        while (j >= 0 && C->rock[j].s > t.s) { C->rock[j + 1] = C->rock[j]; j--; }
        C->rock[j + 1] = t;
    }
    for (int i = 0; i < C->ngate; i++) {
        Gate* g = &C->gate[i];
        CSample c;
        crs_sample(g->s, &c);
        g->d = clampf(g->d, -c.hw + g->hw + 0.4f, c.hw - g->hw - 0.4f);
        resolve_point(g->s, g->d, &g->x, &g->z, &g->y);
        g->th = c.th;
    }
    for (int i = 0; i < C->nlog; i++) {
        Log* l = &C->log[i];
        float s0 = l->x0, d0 = l->z0, s1 = l->x1, d1 = l->z1;
        V3 a = crs_point(s0, d0), b = crs_point(s1, d1);
        l->x0 = a.x; l->z0 = a.z; l->x1 = b.x; l->z1 = b.z;
        l->y = crs_water_y(s0) + 0.12f;
    }
    for (int i = 0; i < C->nbranch; i++) {
        Branch* b = &C->branch[i];
        float mid = (b->d0 + b->d1) * 0.5f;
        V3 p = crs_point(b->s, mid);
        b->x = p.x; b->z = p.z; b->y = p.y + 1.5f;
    }
    for (int i = 0; i < C->neddy; i++) {
        Eddy* e = &C->eddy[i];
        float s = e->x, d = e->z;
        CSample c;
        crs_sample(s, &c);
        d = clampf(d, -c.hw + e->r * 0.6f, c.hw - e->r * 0.6f);
        resolve_point(s, d, &e->x, &e->z, NULL);
    }
    for (int i = 0; i < C->nshaft; i++) {
        Shaft* sh = &C->shaft[i];
        resolve_point(sh->x, sh->z, &sh->x, &sh->z, &sh->y);
    }
    // whitewater: fast water, waves, drops and boulders all churn it up
    for (int i = 0; i < n; i++) {
        CSample* c = &C->smp[i];
        float s = i * CDS;
        float r = c->rough + saturate((c->speed - 4.2f) * 0.25f);
        for (int w = 0; w < C->nwave; w++)
            if (s > C->wave[w].s0 - 2 && s < C->wave[w].s1 + 2) r += C->wave[w].amp;
        for (int k = 0; k < C->ndrop; k++) r += 0.9f * expf(-fabsf(s - C->drop[k].s - 1.0f) * 0.35f);
        c->rough = saturate(r);
    }
    build_lines();
}

// ---------------------------------------------------------------- queries

void crs_sample(float s, CSample* out) {
    const Course* C = &g_crs;
    float f = s / CDS;
    if (f <= 0) { *out = C->smp[0]; return; }
    int i = (int)f;
    if (i >= C->n - 1) { *out = C->smp[C->n - 1]; return; }
    float t = f - i;
    const CSample *a = &C->smp[i], *b = &C->smp[i + 1];
    *out = *a;
    out->x = lerpf(a->x, b->x, t);
    out->z = lerpf(a->z, b->z, t);
    // across a drop the surface steps at the lip instead of ramping
    out->y = (a->y - b->y > 0.5f) ? (t < 0.5f ? a->y : b->y) : lerpf(a->y, b->y, t);
    out->th = a->th + wrap_pi(b->th - a->th) * t;
    out->tx = sinf(out->th);
    out->tz = cosf(out->th);
    out->hw = lerpf(a->hw, b->hw, t);
    out->speed = lerpf(a->speed, b->speed, t);
    out->curv = lerpf(a->curv, b->curv, t);
    out->rough = lerpf(a->rough, b->rough, t);
    out->tau = lerpf(a->tau, b->tau, t);
    out->depth = lerpf(a->depth, b->depth, t);
    out->wall[0] = lerpf(a->wall[0], b->wall[0], t);
    out->wall[1] = lerpf(a->wall[1], b->wall[1], t);
    out->cave = lerpf(a->cave, b->cave, t);
}

float crs_start_s(float d) {
    float lane = minf(fabsf(d) / START_LANE, 2.0f);
    return g_crs.start_s + 0.35f * maxf(lane * lane - 0.25f, 0);
}

float crs_water_y(float s) {
    CSample c;
    crs_sample(s, &c);
    return c.y;
}

V3 crs_point(float s, float d) {
    CSample c;
    crs_sample(s, &c);
    return v3(c.x + c.tz * d, c.y, c.z - c.tx * d);
}

void crs_project(float x, float z, int* hint, float* s_out, float* d_out) {
    const Course* C = &g_crs;
    int i = clampi(hint ? *hint : 0, 0, C->n - 2);
    // walk to the sample whose slab contains the point (a few steps at most for a moving raft)
    for (int it = 0; it < 64; it++) {
        const CSample* c = &C->smp[i];
        float a = (x - c->x) * c->tx + (z - c->z) * c->tz;
        if (a > CDS && i < C->n - 2) { i++; continue; }
        if (a < 0 && i > 0) { i--; continue; }
        break;
    }
    const CSample *a = &C->smp[i], *b = &C->smp[i + 1];
    float ax = (x - a->x) * a->tx + (z - a->z) * a->tz;
    float bx = (x - b->x) * b->tx + (z - b->z) * b->tz;
    // blend the two slabs so s and d stay continuous through bends
    float t = clampf(ax / maxf(ax - bx, 1e-3f), 0.0f, 1.0f);
    float ad = (x - a->x) * a->tz - (z - a->z) * a->tx;
    float bd = (x - b->x) * b->tz - (z - b->z) * b->tx;
    if (hint) *hint = i;
    *s_out = (i + t) * CDS;
    if (i == 0 && ax < 0) *s_out = ax;
    *d_out = lerpf(ad, bd, t);
}

float crs_wall_height(float s, float d) {
    CSample c;
    crs_sample(s, &c);
    float e = fabsf(d) - c.hw;
    if (e <= 0) return -c.depth;
    float w = c.wall[d > 0 ? 0 : 1];
    switch (c.theme) {
        case TH_FOREST: return w * smoothstep(0.0f, 4.5f, e) + maxf(0.0f, e - 6.0f) * 0.3f;
        case TH_ESTUARY: return w * smoothstep(0.0f, 7.0f, e);
        default: return w * smoothstep(0.0f, 2.6f, e) + maxf(0.0f, e - 4.0f) * 0.25f;
    }
}

int crs_drop_at(float s0, float s1) {
    const Course* C = &g_crs;
    for (int i = 0; i < C->ndrop; i++)
        if (s0 < C->drop[i].s && s1 >= C->drop[i].s) return i;
    return -1;
}

static int rock_lower(float s) {
    const Course* C = &g_crs;
    int lo = 0, hi = C->nrock;
    while (lo < hi) {
        int m = (lo + hi) >> 1;
        if (C->rock[m].s < s) lo = m + 1; else hi = m;
    }
    return lo;
}

// a crest bows upstream toward the banks and never stands quite in line
float crs_wave_phase(const Waves* w, float s, float q) {
    return TAU_F * ((s - w->s0) / w->len + 0.3f * q * q + 0.07f * sinf(q * 6.0f + s * 0.6f));
}

// standing waves, highest down the tongue; q is the offset from it, 1 at the edge of the channel
static float wave_height(float s, float q) {
    const Course* C = &g_crs;
    float y = 0;
    for (int i = 0; i < C->nwave; i++) {
        const Waves* w = &C->wave[i];
        if (s < w->s0 || s > w->s1) continue;
        float env = smoothstep(w->s0, w->s0 + 3, s) * (1 - smoothstep(w->s1 - 3, w->s1, s)) * saturate(1.0f - q * q);
        y += w->amp * env * sinf(crs_wave_phase(w, s, q));
    }
    return y;
}

V3 crs_surface(float s, float d) {
    CSample c;
    crs_sample(s, &c);
    float cen = clampf(-c.curv * c.hw * 6.0f, -0.42f * c.hw, 0.42f * c.hw);
    return v3(c.x + c.tz * d, c.y + wave_height(s, (d - cen) / c.hw), c.z - c.tx * d);
}

void crs_flow(float x, float z, int* hint, Flow* f) {
    const Course* C = &g_crs;
    float s, d;
    crs_project(x, z, hint, &s, &d);
    CSample c;
    crs_sample(s, &c);
    float u = c.speed, hw = c.hw;
    float tx = c.tx, tz = c.tz, nx = c.tz, nz = -c.tx;
    memset(f, 0, sizeof *f);
    f->s = s;
    f->d = d;
    f->hw = hw;
    f->rough = c.rough;
    f->cave = c.cave;
    // the fast tongue runs down the middle and swings to the outside of bends
    float cen = clampf(-c.curv * hw * 6.0f, -0.42f * hw, 0.42f * hw), lhw = hw;
    for (int i = 0; i < C->nisland; i++) {
        const Island* is = &C->island[i];
        if (s < is->s0 - 4 || s > is->s1 + 4) continue;
        float k = smoothstep(is->s0 - 4, is->s0 + 2, s) * (1 - smoothstep(is->s1 - 2, is->s1 + 4, s));
        float lo, hi, fac;
        if (d > is->d) { lo = is->d + is->r; hi = hw; fac = is->fl; }
        else { lo = -hw; hi = is->d - is->r; fac = is->fr; }
        cen = lerpf(cen, (lo + hi) * 0.5f, k);
        lhw = lerpf(lhw, maxf((hi - lo) * 0.5f, 1.0f), k);
        u *= lerpf(1.0f, fac, k);
    }
    float q = (d - cen) / lhw;
    // the wide start pool drains evenly, so no lane of the start line gets a head start
    float shear = 0.68f * smoothstep(C->start_s + 4.0f, C->start_s + 24.0f, s);
    float along = u * clampf(1.0f - shear * q * q, 0.2f, 1.0f), lat = 0;
    // the current splits on an island's nose instead of pinning boats to it
    for (int i = 0; i < C->nisland; i++) {
        const Island* is = &C->island[i];
        float ds = is->s0 - s, dd = d - is->d;
        if (ds > 0 && ds < is->r + 5.0f && fabsf(dd) < is->r + 2.0f) {
            float w = (1.0f - ds / (is->r + 5.0f)) * (1.0f - fabsf(dd) / (is->r + 2.0f));
            lat += (dd >= 0 ? 1.0f : -1.0f) * u * 1.1f * w;
            along *= 1.0f - 0.4f * w;
        }
    }
    float y = c.y;
    // banks cushion the current away from them
    float edge = fabsf(d) - (hw - 1.1f);
    if (edge > 0) {
        lat -= signf(d) * minf(edge, 2.0f) * 1.1f;
        along *= 1.0f - 0.45f * saturate(edge);
    }
    // drops: the water speeds up into the lip; below it the hole pulls back upstream
    for (int i = 0; i < C->ndrop; i++) {
        const Drop* p = &C->drop[i];
        float ds = s - p->s;
        if (ds < -6 || ds > 4) continue;
        bool tongue = fabsf(d - p->tongue_d) < p->tongue_hw;
        if (ds < 0) {
            float k = smoothstep(-6, 0, ds);
            along *= 1.0f + 0.45f * k;
            if (fabsf(d - p->tongue_d) < 4.0f) lat += (p->tongue_d - d) * 0.25f * k;
        } else {
            float w = saturate(1.0f - fabsf(ds - 1.1f) / 2.2f);
            float hole = w * (tongue ? 0.3f : 1.0f);
            along = lerpf(along, -0.9f * c.speed, hole * 0.75f);
            f->hole = maxf(f->hole, hole);
        }
    }
    y += wave_height(s, q);
    float vx = tx * along + nx * lat, vz = tz * along + nz * lat;
    // rocks: a pillow of water piles up in front, an eddy recirculates behind
    for (int i = rock_lower(s - 7.0f); i < C->nrock && C->rock[i].s < s + 4.0f; i++) {
        const Rock* k = &C->rock[i];
        float rx = x - k->x, rz = z - k->z;
        float al = rx * tx + rz * tz, la = rx * nx + rz * nz;
        float dist = sqrtf(rx * rx + rz * rz);
        if (dist < 0.01f) continue;
        float side = la >= 0 ? 1.0f : -1.0f;
        if (al < 0.4f && dist < k->r + 2.4f) {
            float w = 1.0f - saturate((dist - k->r) / 2.4f);
            w *= w * smoothstep(0.4f, -0.8f, al);
            float lp = side * u * 0.85f * w;
            vx += nx * lp - tx * along * 0.4f * w;
            vz += nz * lp - tz * along * 0.4f * w;
            y += 0.16f * k->r * w;
        }
        float wake = k->r * 3.4f + 1.2f;
        if (al > 0 && al < wake && fabsf(la) < k->r * 1.15f + al * 0.12f) {
            float wl = 1.0f - al / wake;
            float wa = 1.0f - fabsf(la) / (k->r * 1.15f + al * 0.12f);
            float w = saturate(wl * 1.6f) * saturate(wa * 2.0f);
            // recirculation: upstream in the middle of the wake, curling in from the sides
            float back = lerpf(along, -0.38f * u, w);
            vx += tx * (back - along) * w - nx * side * u * 0.28f * w;
            vz += tz * (back - along) * w - nz * side * u * 0.28f * w;
            f->eddy = maxf(f->eddy, w);
        }
    }
    // free eddies (inside bends, behind islands): a slow swirl
    for (int i = 0; i < C->neddy; i++) {
        const Eddy* e = &C->eddy[i];
        float rx = x - e->x, rz = z - e->z;
        float r2 = rx * rx + rz * rz;
        if (r2 > e->r * e->r * 2.25f) continue;
        float r = sqrtf(r2), w = 1.0f - saturate((r - e->r * 0.7f) / (e->r * 0.8f));
        float sw = e->str * u * 0.55f * w;
        vx = lerpf(vx, vx * 0.35f, w) + rz * e->spin * sw / maxf(r, 0.4f);
        vz = lerpf(vz, vz * 0.35f, w) - rx * e->spin * sw / maxf(r, 0.4f);
        f->eddy = maxf(f->eddy, w);
    }
    f->vx = vx;
    f->vz = vz;
    f->y = y;
}

float crs_line(int which, float s) {
    const Course* C = &g_crs;
    float f = clampf(s / (CDS * LINE_STEP), 0, (C->n - 1) / LINE_STEP - 1);
    int i = (int)f;
    return lerpf(C->line[which][i], C->line[which][i + 1], f - i);
}

// ---------------------------------------------------------------- racing lines

#define NB 15
static float s_cost[MAX_SAMPLES / LINE_STEP + 2][NB];
static s8 s_from[MAX_SAMPLES / LINE_STEP + 2][NB];

static float node_d(float hw, int b) { return ((float)b / (NB - 1) * 2.0f - 1.0f) * maxf(hw - 1.3f, 0.5f); }

static float node_cost(int which, float s, float d) {
    const Course* C = &g_crs;
    V3 p = crs_point(s, d);
    int hint = (int)(s / CDS);
    Flow f;
    crs_flow(p.x, p.z, &hint, &f);
    CSample c;
    crs_sample(s, &c);
    float sp = f.vx * c.tx + f.vz * c.tz;
    float cost = LINE_STEP * CDS / maxf(sp + 2.2f, 0.6f);
    float margin = which == LINE_RISKY ? 0.55f : 1.15f;
    for (int i = rock_lower(s - 4); i < C->nrock && C->rock[i].s < s + 4; i++) {
        const Rock* k = &C->rock[i];
        float dist = sqrtf((p.x - k->x) * (p.x - k->x) + (p.z - k->z) * (p.z - k->z)) - k->r - RAFT_R;
        if (dist < margin) cost += (margin - dist) * (which == LINE_RISKY ? 1.2f : 3.0f);
    }
    for (int i = 0; i < C->nisland; i++) {
        const Island* is = &C->island[i];
        if (s > is->s0 - 1 && s < is->s1 + 1 && fabsf(d - is->d) < is->r + RAFT_R + 0.4f) cost += 50.0f;
    }
    for (int i = 0; i < C->nlog; i++) {
        const Log* l = &C->log[i];
        float ax = l->x1 - l->x0, az = l->z1 - l->z0, len2 = ax * ax + az * az;
        float t = saturate(((p.x - l->x0) * ax + (p.z - l->z0) * az) / maxf(len2, 1e-3f));
        float dx = p.x - (l->x0 + ax * t), dz = p.z - (l->z0 + az * t);
        if (dx * dx + dz * dz < (l->r + RAFT_R + 0.5f) * (l->r + RAFT_R + 0.5f)) cost += 20.0f;
    }
    for (int i = 0; i < C->nbranch; i++) {
        const Branch* b = &C->branch[i];
        if (fabsf(s - b->s) < 2.0f && d > b->d0 - 0.6f && d < b->d1 + 0.6f) cost += which == LINE_RISKY ? 0.4f : 1.5f;
    }
    for (int i = 0; i < C->ndrop; i++) {
        const Drop* dr = &C->drop[i];
        if (fabsf(s - dr->s) < 2.5f && fabsf(d - dr->tongue_d) > dr->tongue_hw) cost += which == LINE_RISKY ? 0.6f : 2.5f;
    }
    if (which == LINE_GATES)
        for (int i = 0; i < C->ngate; i++) {
            const Gate* g = &C->gate[i];
            if (fabsf(s - g->s) < 1.5f) cost += fabsf(d - g->d) < g->hw * 0.7f ? -1.4f : 0.0f;
        }
    else if (which == LINE_CLEAN)
        for (int i = 0; i < C->ngate; i++) {
            const Gate* g = &C->gate[i];
            // a clean line still takes a gate that costs nothing
            if (fabsf(s - g->s) < 1.5f && fabsf(d - g->d) < g->hw * 0.7f) cost -= 0.25f;
        }
    return cost;
}

static void build_lines(void) {
    Course* C = &g_crs;
    int m = (C->n - 1) / LINE_STEP;
    for (int which = 0; which < N_LINES; which++) {
        for (int j = 0; j < m; j++) {
            float s = j * LINE_STEP * CDS;
            CSample c;
            crs_sample(s, &c);
            for (int b = 0; b < NB; b++) {
                float d = node_d(c.hw, b), nc = node_cost(which, s, d);
                if (j == 0) { s_cost[j][b] = nc + fabsf(d) * 0.1f; s_from[j][b] = (s8)b; continue; }
                float best = 1e9f;
                int bb = b;
                CSample pc;
                crs_sample(s - LINE_STEP * CDS, &pc);
                for (int k = -2; k <= 2; k++) {
                    int pb = b + k;
                    if (pb < 0 || pb >= NB) continue;
                    float pd = node_d(pc.hw, pb), dd = d - pd;
                    float tc = s_cost[j - 1][pb] + dd * dd * 0.08f + fabsf(dd) * 0.05f;
                    if (tc < best) { best = tc; bb = pb; }
                }
                s_cost[j][b] = best + nc;
                s_from[j][b] = (s8)bb;
            }
        }
        int b = 0;
        for (int k = 1; k < NB; k++)
            if (s_cost[m - 1][k] < s_cost[m - 1][b]) b = k;
        for (int j = m - 1; j >= 0; j--) {
            CSample c;
            crs_sample(j * LINE_STEP * CDS, &c);
            C->line[which][j] = node_d(c.hw, b);
            b = s_from[j][b];
        }
        C->line[which][m] = C->line[which][m - 1];
        C->line[which][m + 1] = C->line[which][m - 1];
        // smooth the staircase of bins into a line a crew would actually paddle
        for (int pass = 0; pass < 3; pass++)
            for (int j = 1; j < m - 1; j++)
                C->line[which][j] = C->line[which][j] * 0.5f + (C->line[which][j - 1] + C->line[which][j + 1]) * 0.25f;
    }
}
