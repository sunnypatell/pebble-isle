// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// beach bocce solo ladder: fifteen set pieces that teach the roll, the lob, the slope, the wet
// band and curl, then test them: splitting a pair, knocking a ball off the jack, lobbing over
// driftwood, guarding a point, and one last end against the beach's best
#include "bocce.h"

#include "../../core/test.h"

// own: 1 = yours, 0 = a rival's. distances are surface gaps in metres
const Stage STAGES[N_STAGES] = {
    {"First Roll", "Roll a ball to rest inside the ring.", 3, GOAL_RING, SHOT_ROLL, 0.5f, 0.0f, 7.0f, 0, {{0}}, false, 0, -1},
    {"Soft Landing", "Lob it high: it stops almost where it lands.", 3, GOAL_RING, SHOT_LOB, 0.4f, 0.4f, 9.0f, 0, {{0}}, false, 0, -1},
    {"On the Slope", "The beach falls toward the sea. Aim uphill of the jack.", 3, GOAL_RING, -1, 0.3f, 1.25f, 10.0f, 0, {{0}}, false, 0, -1},
    {"Wet Sand Run", "Damp sand by the water runs fast. Throw it softer.", 3, GOAL_RING, -1, 0.45f, -1.2f, 11.8f, 0, {{0}}, false, 0, -1},
    {"Curl Around", "A ball blocks the line. Bend around it with curl.", 3, GOAL_AROUND, SHOT_ROLL, 0.35f, 0.0f, 9.5f, 1, {{0, 0.0f, 8.2f}}, false, 0, -1},
    {"Take the Point", "Finish closer than the rival's ball.", 3, GOAL_CLOSEST, -1, 0, -0.3f, 8.5f, 1, {{0, -0.25f, 8.323f}}, false, 0, -1},
    {"Split the Pair", "Thread the gap without touching either ball.", 3, GOAL_SPLIT, -1, 0.4f, 0.2f, 10.0f, 2, {{0, 0.04f, 8.6f}, {0, 0.38f, 8.6f}}, false, 0,
     -1},
    {"Knock It Out", "Drive their ball half a meter away. Don't move the jack.", 3, GOAL_KNOCK, -1, 0.5f, 0.0f, 9.0f, 1, {{0, 0.12f, 8.85f}}, false, 0, 0},
    {"Over the Driftwood", "Driftwood blocks the way. Go over it.", 3, GOAL_OVER, -1, 0.45f, -0.2f, 10.5f, 0, {{0}}, true, 8.7f, -1},
    {"Move the Jack", "Knock the jack back toward your ball.", 3, GOAL_JACK, -1, 0.15f, 0.1f, 8.0f, 2, {{1, 0.1f, 8.78f}, {0, -0.12f, 7.86f}}, false, 0, -1},
    {"Set a Guard", "You hold the point. Park a ball in the box to guard it.", 2, GOAL_GUARD, -1, 0, 0.0f, 9.0f, 1, {{1, 0.03f, 9.1f}}, false, 0, -1},
    {"Take Two", "After three balls, hold two points.", 3, GOAL_POINTS, -1, 2, 0.3f, 10.0f, 2, {{0, 0.3f, 9.78f}, {0, -0.2f, 10.3f}}, false, 0, -1},
    {"Slope and Gap", "Use the slope to roll through the gap.", 3, GOAL_AROUND, -1, 0.35f, 1.15f, 11.0f, 2, {{0, 0.78f, 9.5f}, {0, 1.16f, 9.3f}}, false, 0, -1},
    {"Clear the Head", "Two rival balls sit by the jack. Finish closer.", 3, GOAL_CLOSEST, -1, 0, -0.5f, 9.5f, 2, {{0, -0.44f, 9.338f}, {0, -0.66f, 9.63f}},
     false, 0, -1},
    {"Beach Champion", "Win one round against the beach champion.", 3, GOAL_END, -1, 0, 0, 0, 0, {{0}}, false, 0, -1},
};

static int s_lb[6];
static V3 s_lb0[6], s_jack0;

int ladder_ball(int k) { return k >= 0 && k < 6 ? s_lb[k] : -1; }

// how far in front of the jack the stage's nearest thing lies
float ladder_depth(void) {
    const Stage* S = &STAGES[G.stage];
    if (S->goal == GOAL_END) return 0;
    float d = S->goal == GOAL_GUARD ? 1.0f : 0;
    if (S->log) d = maxf(d, S->jz - S->log_z);
    for (int k = 0; k < S->nb; k++) d = maxf(d, S->jz - S->b[k].z);
    return d;
}

// and how far beyond it the furthest one does
float ladder_reach(void) {
    const Stage* S = &STAGES[G.stage];
    float d = 0;
    for (int k = 0; k < S->nb; k++) d = maxf(d, S->b[k].z - S->jz);
    return d;
}

void ladder_setup(int stage) {
    const Stage* S = &STAGES[stage];
    for (int k = 0; k < 6; k++) s_lb[k] = -1;
    phys_set_obstacle(S->log, S->jx, S->log_z);
    if (S->goal == GOAL_END) return;
    phys_place(-1, S->jx, S->jz);
    s_jack0 = g_ph.ball[0].p;
    for (int k = 0; k < S->nb; k++) {
        s_lb[k] = phys_place(S->b[k].own ? 0 : 1, S->b[k].x, S->b[k].z);
        if (s_lb[k] >= 0) s_lb0[k] = g_ph.ball[s_lb[k]].p;
    }
    test_log("bocce ladder: stage %d %s, jack (%.2f, %.2f), %d balls laid", stage + 1, S->name, S->jx, S->jz, S->nb);
}

static bool layout_ball(int i) {
    for (int k = 0; k < 6; k++)
        if (s_lb[k] == i) return true;
    return false;
}

static float jack_moved(const Phys* P) { return v3_dist_xz(P->ball[0].p, s_jack0); }

static bool layout_disturbed(const Phys* P, float tol) {
    const Stage* S = &STAGES[G.stage];
    for (int k = 0; k < S->nb; k++)
        if (s_lb[k] >= 0 && (!P->ball[s_lb[k]].live || v3_dist_xz(P->ball[s_lb[k]].p, s_lb0[k]) > tol)) return true;
    return false;
}

static bool touched_layout(const Phys* P, int thrown) {
    if (thrown < 0) return false;
    const Stage* S = &STAGES[G.stage];
    for (int k = 0; k < S->nb; k++)
        if (s_lb[k] >= 0 && (P->ball[thrown].touched & (1u << s_lb[k]))) return true;
    return false;
}

// best surface gap of any ball the player threw this stage
static float best_new(const Phys* P, int* which) {
    float best = 99;
    if (which) *which = -1;
    for (int i = 1; i < P->nball; i++) {
        const Ball* b = &P->ball[i];
        if (!b->live || b->out || b->owner != 0 || layout_ball(i)) continue;
        float d = ball_dist(P, i);
        if (d < best) {
            best = d;
            if (which) *which = i;
        }
    }
    return best;
}

static bool in_guard_box(const Phys* P, int i) {
    const Ball* b = &P->ball[i];
    const Ball* j = &P->ball[0];
    return b->live && !b->out && fabsf(b->p.x - j->p.x) < 0.25f && b->p.z < j->p.z - 0.35f && b->p.z > j->p.z - 1.0f;
}

// 1 cleared, -1 failed for good, 0 keep throwing
static int check(const Phys* P, int thrown, bool final_ball) {
    const Stage* S = &STAGES[G.stage];
    const Ball* j = &P->ball[0];
    if (!j->live || j->out) return -1;
    int pts = 0;
    int h = holder_of(P, &pts, NULL);
    switch (S->goal) {
        case GOAL_RING:
        case GOAL_OVER: return best_new(P, NULL) <= S->r ? 1 : 0;
        case GOAL_CLOSEST: return h == 0 ? 1 : 0;
        case GOAL_KNOCK: {
            if (jack_moved(P) >= 0.12f) return -1;
            int t = s_lb[S->target];
            if (t < 0 || !P->ball[t].live || P->ball[t].out || ball_dist(P, t) >= S->r) return 1;
            return 0;
        }
        case GOAL_SPLIT:
        case GOAL_AROUND:
            if (layout_disturbed(P, 0.05f)) return -1;
            if (thrown > 0 && P->ball[thrown].live && !P->ball[thrown].out && !touched_layout(P, thrown) && ball_dist(P, thrown) <= S->r) return 1;
            return 0;
        case GOAL_JACK: return h == 0 && jack_moved(P) >= S->r ? 1 : 0;
        case GOAL_GUARD:
            if (h != 0 || jack_moved(P) >= 0.05f) return -1;
            for (int i = 1; i < P->nball; i++)
                if (P->ball[i].owner == 0 && !layout_ball(i) && in_guard_box(P, i)) return 1;
            return 0;
        case GOAL_POINTS:
            if (!final_ball) return 0;
            return h == 0 && pts >= (int)S->r ? 1 : -1;
        default: return 0;
    }
}

int ladder_check(const Phys* P, bool final_ball) { return check(P, G.thrown, final_ball); }

// how good a rehearsed outcome is for the stage: clear it, or come as close as possible
float ladder_value(const Phys* P, int thrown) {
    const Stage* S = &STAGES[G.stage];
    const Ball* j = &P->ball[0];
    if (!j->live || j->out) return -5;
    int r = check(P, thrown, G.pl[0].left <= 1);
    if (r > 0) return 3;
    if (r < 0) return -3;
    float mine = thrown > 0 && P->ball[thrown].live && !P->ball[thrown].out ? ball_dist(P, thrown) : 5;
    int pts = 0;
    int h = holder_of(P, &pts, NULL);
    switch (S->goal) {
        case GOAL_KNOCK: {
            int t = s_lb[S->target];
            return t > 0 ? ball_dist(P, t) / S->r - 1 - jack_moved(P) * 4 : -2;
        }
        case GOAL_JACK: return (h == 0 ? 1.0f : 0) + jack_moved(P) - 1;
        case GOAL_GUARD: {
            if (thrown <= 0) return -2;
            const Ball* b = &P->ball[thrown];
            return -v3_dist_xz(b->p, v3(j->p.x, 0, j->p.z - 0.65f));
        }
        case GOAL_POINTS: return h == 0 ? pts * 0.8f - 1 : -mine - 0.5f;
        case GOAL_SPLIT:
        case GOAL_AROUND: return (touched_layout(P, thrown) ? -1.5f : 0) - mine;
        default: return -mine;
    }
}

void ladder_draw_zones(void) {
    const Stage* S = &STAGES[G.stage];
    const Ball* j = &g_ph.ball[0];
    if (!j->live || S->goal == GOAL_END) return;
    GXColor c = rgba(255, 236, 170, 200);
    switch (S->goal) {
        case GOAL_RING:
        case GOAL_OVER:
        case GOAL_SPLIT:
        case GOAL_AROUND:
            // a ball whose centre sits inside this ring is within the stage's distance
            art_ground_ring(j->p, S->r + JACK_R + BALL_R, c);
            break;
        case GOAL_GUARD: art_ground_box(j->p.x - 0.25f, j->p.z - 1.0f, j->p.x + 0.25f, j->p.z - 0.35f, c); break;
        default: break;
    }
}
