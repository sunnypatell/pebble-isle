// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// honest visual search for cpus and the autotest bot. the agent only learns what is under
// its own gaze: it fixates spots on screen, examines the pebs inside a small fovea, may
// miss the answer or mistake a look-alike, and moves a springy cursor like a hand would
#include "spot_internal.h"
#include "../../core/input.h"
#include "../../core/test.h"

#include <stdlib.h>

typedef struct { float dwell, fovea, hit, err, k, confirm, react; } Skill;

// skill sets the level; style sets the personality. sprinters skim and guess early,
// steady players take longer looks and rarely misclick, scanners sweep the crowd in rows
static Skill skill_of(float s, int style) {
    float u = clampf(s, 0, 2) * 0.5f;
    Skill k;
    k.dwell = lerpf(0.52f, 0.25f, u);
    k.fovea = lerpf(62, 98, u);
    k.hit = lerpf(0.5f, 0.86f, u);
    k.err = lerpf(0.2f, 0.04f, u);
    k.k = lerpf(38, 92, u);
    k.confirm = lerpf(0.42f, 0.13f, u);
    k.react = lerpf(1.0f, 0.4f, u);
    switch (style) {
        case STYLE_SPRINTER:
            k.dwell *= 0.7f; k.err = minf(0.4f, k.err * 2.2f); k.confirm *= 0.5f; k.react *= 0.7f; k.hit *= 0.92f; k.k *= 1.25f;
            break;
        case STYLE_STEADY:
            k.dwell *= 1.32f; k.err *= 0.3f; k.confirm *= 1.6f; k.react *= 1.2f; k.hit = minf(0.97f, k.hit * 1.1f); k.fovea *= 1.1f; k.k *= 0.85f;
            break;
        case STYLE_SCANNER:
            k.dwell *= 0.95f; k.err *= 0.8f;
            break;
        default: break;
    }
    return k;
}

// detection, dwell, fovea and mistake multipliers per rule
static void rule_factors(RuleId r, float* det, float* dw, float* fov, float* er) {
    *det = 1; *dw = 1; *fov = 1; *er = 1;
    switch (r) {
        case R_TWINS: *dw = 1.1f; *er = 0.8f; break;
        case R_OFFBEAT: *det = 0.72f; *dw = 1.7f; *fov = 0.9f; break;
        case R_MOOD: *det = 0.8f; *dw = 1.35f; *fov = 0.8f; break;
        case R_LIGHTS: *det = 0.92f; *dw = 1.15f; break;
        case R_SHADOW: *det = 0.78f; *dw = 1.25f; *er = 1.3f; break;
        case R_LOST: *det = 0.85f; *dw = 1.25f; *er = 1.2f; break;
        default: break;
    }
}

static float similarity(int i) {
    const Round* r = &spot_g.r;
    const Member* mb = &spot_g.m[i];
    switch (r->rule) {
        case R_WANTED:
        case R_LIGHTS: return 1 - saturate(spot_look_diff(&mb->look, &r->poster, DIFF_PORTRAIT) / 2.6f);
        case R_SHADOW: return 1 - saturate(spot_look_diff(&mb->look, &r->poster, DIFF_SHAPE) / 2.2f);
        case R_TWINS: {
            float best = 9;
            for (int j = 0; j < r->n; j++)
                if (j != i) best = minf(best, spot_look_diff(&mb->look, &spot_g.m[j].look, DIFF_CROWD));
            return 1 - saturate(best / 2.6f);
        }
        case R_LOST: return mb->role == ROLE_CANDIDATE ? 0.55f : 0.03f;
        case R_OFFBEAT:
        case R_MOOD: return 0.22f;
        default: return 0.2f;
    }
}

static int mini(int a, int b) { return a < b ? a : b; }

static float pace_of(int slot) {
    const Player* p = &spot_g.pl[slot];
    if (spot_g.solo || p->human) return 1;
    // gentle rubber band: cpus ahead of the best human relax, cpus behind lean in
    int best = -1;
    bool any_human = false;
    for (int i = 0; i < spot_g.setup.count; i++)
        if (i != slot && spot_g.pl[i].human) { any_human = true; if (spot_g.pl[i].points > best) best = spot_g.pl[i].points; }
    if (!any_human)
        for (int i = 0; i < spot_g.setup.count; i++)
            if (i != slot && spot_g.pl[i].points > best) best = spot_g.pl[i].points;
    float lead = clampf((float)(p->points - best), -2, 3);
    return 1 + 0.13f * lead;
}

void spot_ai_round_start(int slot) {
    Player* p = &spot_g.pl[slot];
    Agent* a = &p->ai;
    Skill k = skill_of(p->skill, a->style);
    a->state = AI_WAIT;
    memset(a->memo, 0, sizeof a->memo);
    a->timer = k.react * rng_range(&a->rng, 0.8f, 1.3f);
    a->dwell = 0;
    a->chosen = a->follow = a->btn = -1;
    for (int i = 0; i < SPOT_MAX; i++) a->seen_t[i] = -100;
    a->counted = false;
    a->count_i = -1;
    a->hold = false;
    a->hold_frames = 0;
    a->think = 0;
    a->gx = a->x;
    a->gy = a->y;
}

static void choose_fixation(Agent* a) {
    const Round* r = &spot_g.r;
    int pick = -1;
    float best = -1;
    for (int i = 0; i < r->n; i++) {
        const Member* mb = &spot_g.m[i];
        if (!mb->vis || mb->sy < 70 || mb->sy > UI_H - 60) continue;
        if (spot_g.t - a->seen_t[i] < 2.6f) continue;
        float dx = mb->sx - a->x, dy = mb->sy - a->y;
        float d = sqrtf(dx * dx + dy * dy);
        float w;
        if (a->style == STYLE_SCANNER) {
            // reading order: bands top to bottom, alternating direction
            int band = (int)(mb->sy / 85.0f);
            float along = (band & 1) ? UI_W - mb->sx : mb->sx;
            w = 1e6f - band * 2000.0f - along + rng_range(&a->rng, 0, 40);
        } else if (a->style == STYLE_SPRINTER) {
            w = rng_range(&a->rng, 0.3f, 1.0f) * expf(-d / 420.0f);
        } else {
            w = rng_range(&a->rng, 0.15f, 1.0f) * expf(-d / 230.0f);
        }
        if (w > best) { best = w; pick = i; }
    }
    if (pick < 0) pick = rng_int(&a->rng, r->n);
    const Member* mb = &spot_g.m[pick];
    a->gx = mb->sx + rng_range(&a->rng, -22, 22);
    a->gy = mb->sy + rng_range(&a->rng, -16, 16);
}

static bool is_target_for(const Player* p, int i) {
    const Round* r = &spot_g.r;
    if (r->rule == R_TWINS) {
        if (i == p->twin_pick) return false;
        return i == r->target || i == r->twin;
    }
    return spot_is_answer(i);
}

static void examine(int slot, Skill k, float det, float fov, float er) {
    Player* p = &spot_g.pl[slot];
    Agent* a = &p->ai;
    const Round* r = &spot_g.r;
    if (r->rule == R_LIGHTS) fov = minf(fov, 80);
    a->chosen = -1;
    for (int i = 0; i < r->n; i++) {
        const Member* mb = &spot_g.m[i];
        if (!mb->vis) continue;
        float dx = mb->sx - a->x, dy = mb->sy - a->y;
        if (dx * dx + dy * dy > fov * fov) continue;
        if (spot_g.t - a->seen_t[i] < 2.6f) continue;
        float prev = a->seen_t[i];
        a->seen_t[i] = spot_g.t;
        float roll = rng_f(&a->rng);
        if (is_target_for(p, i)) {
            float pd = k.hit * det * (1 - 0.35f * r->sim) * (1 - 0.25f * r->motion);
            if (r->rule == R_SNAP) pd = k.hit * (a->memo[i] ? 0.95f : 0.15f);
            if (r->rule == R_TWINS) {
                // a twin only clicks once its partner has been seen too
                int partner = i == r->target ? r->twin : r->target;
                bool partner_seen = p->twin_pick == partner || spot_g.t - a->seen_t[partner] < 8.0f;
                pd *= partner_seen ? 1.0f : 0.12f;
                (void)prev;
            }
            if (roll < pd) { a->chosen = i; break; }
        } else {
            float pf = k.err * er * similarity(i);
            if (r->rule == R_SNAP) pf = k.err * (a->memo[i] ? 0.15f : 0.6f);
            if (roll < pf) { a->chosen = i; break; }
        }
    }
    if (a->chosen >= 0) {
        a->state = AI_HOME;
        a->think = k.confirm * rng_range(&a->rng, 0.8f, 1.4f);
    }
}

static void spring(Agent* a, float k, int slot) {
    float c = 2.0f * sqrtf(k) * 0.74f;
    float ax = k * (a->gx - a->x) - c * a->vx;
    float ay = k * (a->gy - a->y) - c * a->vy;
    a->vx += ax * DT;
    a->vy += ay * DT;
    a->tremor += DT;
    a->x += a->vx * DT + 0.35f * sinf(a->tremor * 11.0f + slot * 1.3f);
    a->y += a->vy * DT + 0.3f * sinf(a->tremor * 13.0f + slot * 2.1f);
    a->x = clampf(a->x, 4, UI_W - 4);
    a->y = clampf(a->y, 4, UI_H - 4);
}

static void press(Agent* a) {
    a->hold = true;
    a->hold_frames = 4;
    a->state = AI_DONE;
}

static void target_xy(const Member* mb, float* x, float* y) {
    *x = mb->sx;
    *y = mb->sy;
    int idx = (int)(mb - spot_g.m);
    static const float along[] = {0.5f, 0.22f, 0.38f, 0.68f, 0.1f};
    for (int k = 0; k < ARRAY_LEN(along); k++) {
        float yy = lerpf(mb->hy, mb->fy, along[k]);
        if (spot_pick(mb->sx, yy) == idx) { *y = yy; return; }
    }
}

void spot_ai_step(int slot) {
    Player* p = &spot_g.pl[slot];
    Agent* a = &p->ai;
    const Round* r = &spot_g.r;
    Skill k = skill_of(p->skill, a->style);
    float pace = pace_of(slot);
    float det, dwm, fovm, er;
    rule_factors(r->rule, &det, &dwm, &fovm, &er);
    Phase ph = spot_g.phase;
    float stiff = k.k;

    if (a->hold_frames > 0 && --a->hold_frames == 0) a->hold = false;

    // during the countdown the hand rests near the crowd: the search starts at GO
    bool counting = ph == PH_COUNT && r->rule != R_SPEED;
    if (ph == PH_CARD || ph == PH_REVEAL || ph == PH_TIMEUP || ph == PH_FINISH || counting) {
        // idle hand: drift toward a resting spot
        a->gx = lerpf(a->gx, UI_W * (0.2f + 0.2f * slot), 0.02f);
        a->gy = lerpf(a->gy, UI_H * (counting ? 0.5f : 0.62f), 0.02f);
        a->hold = false;
        spring(a, stiff * 0.5f, slot);
        return;
    }
    if (p->frozen > 0 || p->out) {
        a->hold = false;
        a->gx = a->x;
        a->gy = a->y + 6;
        spring(a, stiff * 0.3f, slot);
        if (p->out) return;
        if (a->state == AI_DONE || a->state == AI_HOME) {
            if (a->chosen >= 0 && !(r->rule == R_TWINS && p->twin_pick == a->chosen)) a->seen_t[a->chosen] = 1e6f;
            a->chosen = -1;
            a->state = AI_SCAN;
            a->dwell = k.dwell;
        }
        return;
    }

    // ---- per-rule strategies that are not plain visual search
    if (r->rule == R_SNAP && ph == PH_WATCH) {
        // memorize: look around the crowd; whoever falls in the fovea is remembered
        a->dwell -= DT;
        if (a->dwell <= 0 && !r->snap_done) {
            for (int i = 0; i < r->n; i++) {
                const Member* mb = &spot_g.m[i];
                if (mb->vis && hypotf(mb->sx - a->x, mb->sy - a->y) < k.fovea * 1.1f) a->memo[i] = 1;
            }
            for (int i = 0; i < r->n; i++)
                if (a->memo[i]) a->seen_t[i] = spot_g.t;
            choose_fixation(a);
            a->dwell = k.dwell * 1.15f * rng_range(&a->rng, 0.8f, 1.2f);
        }
        if (r->snap_done) {
            for (int i = 0; i < r->n; i++) a->seen_t[i] = -100;
            a->state = AI_WAIT;
            a->timer = k.react * 0.6f;
        }
        spring(a, stiff, slot);
        return;
    }
    if (r->rule == R_SHUFFLE) {
        if (ph == PH_WATCH) {
            if (spot_g.pt > 0.35f + k.react * 0.4f && a->follow < 0) a->follow = r->target;
            if (a->follow >= 0) {
                // each swap the followed clone is in is a chance to lose it
                if (r->sw_n > 0 && a->count_i != r->shuffle_left) {
                    a->count_i = r->shuffle_left;
                    int s = spot_g.m[a->follow].slot;
                    for (int q = 0; q < r->sw_n; q++) {
                        int other = r->sw_a[q] == s ? r->sw_b[q] : r->sw_b[q] == s ? r->sw_a[q] : -1;
                        if (other < 0) continue;
                        float lose = lerpf(0.2f, 0.05f, p->skill * 0.5f) * lerpf(0.7f, 1.5f, r->diff) * (r->sw_n > 1 ? 1.4f : 1.0f);
                        if (rng_f(&a->rng) < lose) a->follow = r->slot_member[other];
                    }
                }
                target_xy(&spot_g.m[a->follow], &a->gx, &a->gy);
            }
            spring(a, stiff * 1.2f, slot);
            return;
        }
        if (ph == PH_HUNT) {
            if (a->state == AI_WAIT && a->timer > 0) {
                a->timer -= DT;
                spring(a, stiff, slot);
                return;
            }
            if (a->follow < 0) a->follow = rng_int(&a->rng, r->n);
            if (a->seen_t[a->follow] > 1e5f) {
                int s0 = spot_g.m[a->follow].slot, best = -1;
                float bd = 1e9f;
                for (int i = 0; i < r->n; i++) {
                    if (a->seen_t[i] > 1e5f) continue;
                    float d = fabsf((float)(spot_g.m[i].slot - s0)) + rng_range(&a->rng, 0, 1.5f);
                    if (d < bd) { bd = d; best = i; }
                }
                a->follow = best >= 0 ? best : rng_int(&a->rng, r->n);
            }
            if (a->state == AI_WAIT || a->state == AI_SCAN) {
                a->chosen = a->follow;
                a->state = AI_HOME;
                a->think = k.confirm + rng_range(&a->rng, 0.1f, 0.5f) * pace;
            }
        }
    }

    if (r->rule == R_COUNT && ph != PH_CARD) {
        if (a->state == AI_WAIT) {
            a->timer -= DT;
            if (a->timer <= 0) { a->state = AI_SCAN; a->count_i = 0; a->dwell = 0; }
            spring(a, stiff, slot);
            return;
        }
        if (a->state == AI_SCAN) {
            // sweep the gaze over everyone, left to right, counting as it goes
            a->dwell -= DT / pace;
            if (a->dwell <= 0) {
                int next = -1;
                float bx = 1e9f;
                float from = a->count_i == 0 ? -1e9f : a->vx * 0 + a->gx;
                for (int i = 0; i < r->n; i++) {
                    const Member* mb = &spot_g.m[i];
                    if (!mb->vis || spot_g.t - a->seen_t[i] < 30) continue;
                    if (mb->sx >= from - 30 && mb->sx < bx) { bx = mb->sx; next = i; }
                }
                if (next < 0)
                    for (int i = 0; i < r->n; i++)
                        if (spot_g.m[i].vis && spot_g.t - a->seen_t[i] >= 30) { next = i; break; }
                if (next >= 0) {
                    a->seen_t[next] = spot_g.t;
                    target_xy(&spot_g.m[next], &a->gx, &a->gy);
                    a->count_i++;
                    a->dwell = lerpf(0.21f, 0.1f, p->skill * 0.5f) * (1 + 0.5f * r->motion) * rng_range(&a->rng, 0.8f, 1.2f);
                } else {
                    float pc = clampf(lerpf(0.6f, 0.9f, p->skill * 0.5f) - 0.03f * (r->answer - 4) - 0.15f * r->motion, 0.3f, 0.95f);
                    int ans = r->answer;
                    if (rng_f(&a->rng) >= pc) ans += rng_f(&a->rng) < 0.5f ? -1 : 1;
                    a->est = ans;
                    a->btn = 0;
                    for (int b = 0; b < 4; b++)
                        if (abs(r->opts[b] - ans) < abs(r->opts[a->btn] - ans)) a->btn = b;
                    a->state = AI_HOME;
                    a->think = k.confirm * rng_range(&a->rng, 0.9f, 1.5f);
                }
            }
            spring(a, stiff, slot);
            return;
        }
        if (a->state == AI_DONE && a->hold_frames == 0 && ph == PH_HUNT) {
            // that number was wrong: recount in your head and take the closest one left
            int best = -1, bd = 99;
            for (int b = 0; b < 4; b++) {
                if ((spot_g.dead_btns >> b) & 1 || b == a->btn) continue;
                int d = abs(r->opts[b] - a->est) * 2 + rng_int(&a->rng, 2);
                if (d < bd) { bd = d; best = b; }
            }
            if (best >= 0) {
                a->btn = best;
                a->est = r->opts[best];
                a->state = AI_HOME;
                a->think = k.confirm * rng_range(&a->rng, 1.2f, 2.2f);
            }
        }
        if (a->state == AI_HOME) {
            float x, y, w, h;
            spot_ui_button_rect(a->btn, &x, &y, &w, &h);
            a->gx = x + w * 0.5f + 6;
            a->gy = y + h * 0.5f + 4;
            float d = hypotf(a->gx - a->x, a->gy - a->y);
            if (d < 14 && ph == PH_HUNT) {
                a->think -= DT;
                if (a->think <= 0) press(a);
            }
        }
        spring(a, stiff * 1.2f, slot);
        return;
    }

    if (r->rule == R_SPEED && ph == PH_COUNT) {
        if (a->follow < 0) a->follow = rng_int(&a->rng, r->n);
        target_xy(&spot_g.m[a->follow], &a->gx, &a->gy);
        spring(a, stiff * 0.6f, slot);
        return;
    }
    if (r->rule == R_SPEED && ph == PH_HUNT && (a->state == AI_WAIT || a->state == AI_SCAN)) {
        // watch runners for a while, then commit to whoever seems fastest
        if (a->state == AI_WAIT) { a->state = AI_SCAN; a->timer = lerpf(4.2f, 1.9f, p->skill * 0.5f) * lerpf(0.85f, 1.4f, r->diff) * pace; a->dwell = 0; }
        a->timer -= DT;
        a->dwell -= DT;
        if (a->dwell <= 0) {
            int pickr = rng_int(&a->rng, r->n);
            if (rng_f(&a->rng) < 0.5f) pickr = r->rank[rng_int(&a->rng, mini(3, r->n))];
            a->follow = pickr;
            a->dwell = rng_range(&a->rng, 0.6f, 1.1f);
        }
        if (a->follow >= 0) target_xy(&spot_g.m[a->follow], &a->gx, &a->gy);
        if (a->timer <= 0) {
            float pc = lerpf(0.66f, 0.94f, p->skill * 0.5f) * lerpf(1.0f, 0.82f, r->diff);
            a->chosen = rng_f(&a->rng) < pc ? r->rank[0] : r->rank[1 + rng_int(&a->rng, mini(2, r->n - 1))];
            if (a->seen_t[a->chosen] > 1e5f) a->chosen = r->rank[0];
            a->state = AI_HOME;
            a->think = k.confirm;
        }
        spring(a, stiff, slot);
        return;
    }

    // ---- generic visual search
    switch (a->state) {
        case AI_WAIT:
            a->timer -= DT;
            if (a->timer <= 0) { a->state = AI_SCAN; a->dwell = 0; }
            break;
        case AI_SCAN:
            a->dwell -= DT / pace;
            if (a->dwell <= 0) {
                examine(slot, k, det, k.fovea * fovm, er);
                if (a->state == AI_SCAN) {
                    choose_fixation(a);
                    a->dwell = k.dwell * dwm * rng_range(&a->rng, 0.75f, 1.3f);
                }
            }
            break;
        case AI_HOME: {
            if (a->chosen < 0) { a->state = AI_SCAN; break; }
            const Member* mb = &spot_g.m[a->chosen];
            target_xy(mb, &a->gx, &a->gy);
            a->gx += mb->vsx * 8;
            a->gy += mb->vsy * 8;
            stiff *= 1.5f;
            if (ph == PH_HUNT && spot_pick(a->x, a->y) == a->chosen) {
                a->think -= DT;
                if (a->think <= 0) press(a);
            }
            break;
        }
        case AI_DONE:
            if (a->hold_frames == 0) {
                // the click resolved; if the round goes on, keep looking
                if (r->rule == R_TWINS && p->twin_pick == a->chosen && a->chosen >= 0) {
                    int partner = a->chosen == r->target ? r->twin : r->target;
                    if (spot_g.t - a->seen_t[partner] < 8.0f && rng_f(&a->rng) < 0.85f) {
                        a->chosen = partner;
                        a->state = AI_HOME;
                        a->think = k.confirm;
                        break;
                    }
                } else if (a->chosen >= 0) {
                    a->seen_t[a->chosen] = 1e6f;
                }
                a->chosen = -1;
                a->state = AI_WAIT;
                a->timer = rng_range(&a->rng, 0.35f, 0.7f);
                a->dwell = 0;
                a->hold = false;
            }
            break;
    }
    if (r->rule == R_SPEED && a->state == AI_HOME) stiff *= 1.3f;
    spring(a, stiff, slot);
}
