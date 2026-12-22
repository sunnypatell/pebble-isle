// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// pier puck physics: continuous (time of impact) collisions for pucks against rails, posts,
// bumpers, each other and swept mallets, so nothing tunnels at any speed
#include "puck.h"

Phys g_ph;

#define H_SUB      (DT / SUB)
#define DRAG       0.025f         // constant loss, u/s^2, so a dying puck settles
#define E_RAIL     0.90f
#define E_POST     0.80f
#define E_PUCK     0.92f
#define E_BUMP     1.05f
#define ITER_CAP   14
#define ALIVE_V    0.10f

// ---------------------------------------------------------------- table

static void add_wall(Table* t, V2 a, V2 b, float e) {
    if (t->nwall >= MAX_WALLS) return;
    Wall* w = &t->wall[t->nwall++];
    w->a = a;
    w->b = b;
    w->e = e;
    V2 n = v2_norm(v2_perp(v2_sub(b, a)));
    V2 mid = v2_lerp(a, b, 0.5f);
    // every wall faces the middle of the table, which holds for rails and goal slots alike
    if (v2_dot(n, v2_scale(mid, -1)) < 0) n = v2_scale(n, -1);
    w->n = n;
}

float g_hl = RECT_HL, g_hw = RECT_HW, g_goal_hw = 0.30f;
float g_puck_max = 8.0f, g_glide = 0.10f;

// side frame: tangent t and outward o, half extent H along o and half length L along t
static void side_frame(int side, float hl, float hw, V2* t, V2* o, float* H, float* L) {
    *t = side < 2 ? v2(0, 1) : v2(1, 0);
    *o = side == 0 ? v2(-1, 0) : side == 1 ? v2(1, 0) : side == 2 ? v2(0, -1) : v2(0, 1);
    *H = side < 2 ? hl : hw;
    *L = side < 2 ? hw : hl;
}

void table_side(int side, V2* t, V2* o, float* H, float* L) { side_frame(side, g_hl, g_hw, t, o, H, L); }

// walks the rounded perimeter (left side toward the far side, then clockwise round) and
// splits it into rail polylines at the goal mouths
void table_build(Table* t, float hl, float hw, int goal_mask, float goal_hw) {
    memset(t, 0, sizeof *t);
    g_hl = hl;
    g_hw = hw;
    g_goal_hw = goal_hw;
    for (int s = 0; s < 4; s++) t->side_goal[s] = -1;
    V2 pts[96];
    bool gap[96];
    int n = 0;
    const int seg = CORNER_SEG;
    // side order round the loop, the arc that follows each, and each side's running direction
    static const int order[4] = {0, 2, 1, 3};
    static const float arc0[4] = {PI_F, PI_F * 1.5f, 0, PI_F * 0.5f};
    V2 cc[4] = {{-hl + CORNER_R, -hw + CORNER_R}, {hl - CORNER_R, -hw + CORNER_R}, {hl - CORNER_R, hw - CORNER_R}, {-hl + CORNER_R, hw - CORNER_R}};
    V2 a_[4] = {{-hl, hw - CORNER_R}, {-hl + CORNER_R, -hw}, {hl, -hw + CORNER_R}, {hl - CORNER_R, hw}};
    V2 b_[4] = {{-hl, -hw + CORNER_R}, {hl - CORNER_R, -hw}, {hl, hw - CORNER_R}, {-hl + CORNER_R, hw}};
    for (int k = 0; k < 4; k++) {
        int side = order[k];
        V2 a = a_[k], b = b_[k], d = v2_norm(v2_sub(b, a));
        pts[n] = a, gap[n++] = false;
        if (goal_mask & (1 << side)) {
            V2 mid = v2_lerp(a, b, 0.5f);
            pts[n] = v2_sub(mid, v2_scale(d, GOAL_HW)), gap[n++] = true;
            pts[n] = v2_add(mid, v2_scale(d, GOAL_HW)), gap[n++] = false;
        }
        pts[n] = b, gap[n++] = false;
        for (int i = 1; i < seg; i++) {
            float an = arc0[k] + (PI_F * 0.5f) * i / seg;
            pts[n] = v2(cc[k].x + cosf(an) * CORNER_R, cc[k].z + sinf(an) * CORNER_R), gap[n++] = false;
        }
    }
    // start just after the first gap so every polyline runs post to post
    int g0 = -1;
    for (int i = 0; i < n; i++)
        if (gap[i]) {
            g0 = i;
            break;
        }
    int start = g0 < 0 ? 0 : (g0 + 1) % n;
    t->nrail = 0;
    int r = -1;
    // with goals the walk ends on the first gap; without, it closes back on its start
    int count = g0 < 0 ? n + 1 : n;
    for (int k = 0; k < count; k++) {
        int i = (start + k) % n;
        if (r < 0) {
            r = t->nrail++;
            t->rail_n[r] = 0;
        }
        if (t->rail_n[r] < MAX_RAIL_PTS) t->rail[r][t->rail_n[r]++] = pts[i];
        if (gap[i]) r = -1;
    }
    for (int q = 0; q < t->nrail; q++)
        for (int i = 0; i + 1 < t->rail_n[q]; i++) add_wall(t, t->rail[q][i], t->rail[q][i + 1], E_RAIL);
    for (int side = 0; side < 4; side++) {
        if (!(goal_mask & (1 << side))) continue;
        V2 tt, o;
        float H, L;
        side_frame(side, hl, hw, &tt, &o, &H, &L);
        V2 c = v2_scale(o, H);
        V2 p0 = v2_sub(c, v2_scale(tt, GOAL_HW)), p1 = v2_add(c, v2_scale(tt, GOAL_HW));
        V2 b0 = v2_add(p0, v2_scale(o, POCKET_D)), b1 = v2_add(p1, v2_scale(o, POCKET_D));
        add_wall(t, p0, b0, E_POST);
        add_wall(t, p1, b1, E_POST);
        add_wall(t, b0, b1, 0.3f);
        t->post[t->npost++] = p0;
        t->post[t->npost++] = p1;
        Goal* g = &t->goal[t->ngoal];
        g->c = c;
        g->out = o;
        g->hw = GOAL_HW;
        g->side = side;
        t->side_goal[side] = t->ngoal++;
    }
    t->xo = hl + ((goal_mask & 3) ? END_W : RAIL_W);
    t->zo = hw + ((goal_mask & 12) ? END_W : RAIL_W);
}

// ---------------------------------------------------------------- zones (convex, positive winding)

void zone_inset(Zone* z, float r) {
    V2 na[6], pa[6], out[6];
    int n = z->n;
    for (int i = 0; i < n; i++) {
        V2 e = v2_sub(z->v[(i + 1) % n], z->v[i]);
        na[i] = v2_norm(v2_perp(e));
        pa[i] = v2_add(z->v[i], v2_scale(na[i], r));
    }
    for (int i = 0; i < n; i++) {
        int j = (i + n - 1) % n;
        V2 d1 = v2_perp(na[j]), d2 = v2_perp(na[i]);
        float den = v2_cross(d1, d2);
        if (fabsf(den) < 1e-6f) {
            out[i] = pa[i];
            continue;
        }
        float t = v2_cross(v2_sub(pa[i], pa[j]), d2) / den;
        out[i] = v2_add(pa[j], v2_scale(d1, t));
    }
    for (int i = 0; i < n; i++) z->v[i] = out[i];
}

void zone_rect(Zone* z, float x0, float z0, float x1, float z1) {
    z->n = 4;
    z->v[0] = v2(x0, z0);
    z->v[1] = v2(x1, z0);
    z->v[2] = v2(x1, z1);
    z->v[3] = v2(x0, z1);
}

bool zone_contains(const Zone* z, V2 p, float pad) {
    for (int i = 0; i < z->n; i++) {
        V2 a = z->v[i], b = z->v[(i + 1) % z->n], e = v2_sub(b, a);
        if (v2_cross(e, v2_sub(p, a)) / maxf(v2_len(e), 1e-6f) < -pad) return false;
    }
    return true;
}

static V2 seg_closest(V2 p, V2 a, V2 b) {
    V2 ab = v2_sub(b, a);
    float s = clampf(v2_dot(v2_sub(p, a), ab) / maxf(v2_dot(ab, ab), 1e-9f), 0, 1);
    return v2_add(a, v2_scale(ab, s));
}

V2 zone_clamp(const Zone* z, V2 p) {
    if (zone_contains(z, p, 0)) return p;
    V2 best = p;
    float bd = 1e9f;
    for (int i = 0; i < z->n; i++) {
        V2 c = seg_closest(p, z->v[i], z->v[(i + 1) % z->n]);
        float d = v2_len(v2_sub(c, p));
        if (d < bd) {
            bd = d;
            best = c;
        }
    }
    return best;
}

V2 zone_centroid(const Zone* z) {
    V2 c = v2(0, 0);
    for (int i = 0; i < z->n; i++) c = v2_add(c, z->v[i]);
    return v2_scale(c, 1.0f / maxf((float)z->n, 1));
}

// ---------------------------------------------------------------- helpers

static void ev_push(int kind, int puck, int slot, int goal, V2 at, V2 n, float speed) {
    // room is kept for goals: a rattling puck may flood the list, a score must get through
    if (g_ph.nev >= (kind == EV_GOAL ? MAX_EVENTS : MAX_EVENTS - MAX_PUCKS)) {
        g_ph.ev_dropped++;
        return;
    }
    Event* e = &g_ph.ev[g_ph.nev++];
    e->kind = (u8)kind;
    e->puck = (s8)puck;
    e->slot = (s8)slot;
    e->goal = (s8)goal;
    e->at = at;
    e->n = n;
    e->speed = speed;
}

static void cap_speed(V2* v, float vmax) {
    float l = v2_len(*v);
    if (l > vmax) *v = v2_scale(*v, vmax / l);
}

// circle at p moving v against circle at c moving cv, contact distance r
static float toi_circle(V2 p, V2 v, V2 c, V2 cv, float r, float tmax) {
    V2 d = v2_sub(p, c), w = v2_sub(v, cv);
    float b = v2_dot(d, w);
    if (b >= 0) return -1;
    float cc = v2_dot(d, d) - r * r;
    if (cc <= 0) return 0;
    float a = v2_dot(w, w);
    if (a < 1e-12f) return -1;
    float disc = b * b - a * cc;
    if (disc < 0) return -1;
    float t = (-b - sqrtf(disc)) / a;
    return t <= tmax ? maxf(t, 0) : -1;
}

static float toi_wall(V2 p, V2 v, const Wall* w, float r, float tmax) {
    float dv = v2_dot(v, w->n);
    if (dv >= -1e-6f) return -1;
    float d0 = v2_dot(v2_sub(p, w->a), w->n);
    if (d0 < -r) return -1;
    float t = maxf((r - d0) / dv, 0);
    if (t > tmax) return -1;
    V2 c = v2_add(p, v2_scale(v, t)), ab = v2_sub(w->b, w->a);
    float s = v2_dot(v2_sub(c, w->a), ab) / v2_dot(ab, ab);
    return (s >= 0 && s <= 1) ? t : -1;
}

static void bounce(V2* v, V2 n, float e, float grip) {
    float vn = v2_dot(*v, n);
    if (vn >= 0) return;
    V2 vt = v2_sub(*v, v2_scale(n, vn));
    *v = v2_add(v2_scale(vt, 1 - grip), v2_scale(n, -e * vn));
}

static V2 mal_at(const Mallet* m, float t) { return v2_lerp(m->p0, m->p1, t / H_SUB); }
static V2 mal_vel(const Mallet* m) { return v2_scale(v2_sub(m->p1, m->p0), 1.0f / H_SUB); }

// pushes a circle out of the rails, posts and bumpers; true if anything moved it
static bool push_out(V2* p, V2* v, float r, V2* nsum) {
    bool hit = false;
    const Table* t = &g_ph.t;
    for (int i = 0; i < t->nwall; i++) {
        const Wall* w = &t->wall[i];
        float d = v2_dot(v2_sub(*p, w->a), w->n);
        if (d >= r || d < -r) continue;
        V2 ab = v2_sub(w->b, w->a);
        float s = v2_dot(v2_sub(*p, w->a), ab) / v2_dot(ab, ab);
        if (s < 0 || s > 1) continue;
        *p = v2_add(*p, v2_scale(w->n, r - d));
        if (v) bounce(v, w->n, w->e, 0);
        if (nsum) *nsum = v2_add(*nsum, w->n);
        hit = true;
    }
    for (int i = 0; i < t->npost; i++) {
        V2 d = v2_sub(*p, t->post[i]);
        float l = v2_len(d);
        if (l >= r || l < 1e-6f) continue;
        V2 n = v2_scale(d, 1 / l);
        *p = v2_add(t->post[i], v2_scale(n, r));
        if (v) bounce(v, n, E_POST, 0);
        if (nsum) *nsum = v2_add(*nsum, n);
        hit = true;
    }
    for (int i = 0; i < t->nbump; i++) {
        V2 d = v2_sub(*p, t->bump[i].c);
        float l = v2_len(d), rr = r + t->bump[i].r;
        if (l >= rr || l < 1e-6f) continue;
        V2 n = v2_scale(d, 1 / l);
        *p = v2_add(t->bump[i].c, v2_scale(n, rr));
        if (v) bounce(v, n, E_POST, 0);
        if (nsum) *nsum = v2_add(*nsum, n);
        hit = true;
    }
    return hit;
}

// ---------------------------------------------------------------- mallets

static void mallet_move(Mallet* m) {
    m->p0 = m->p;
    float vmax = m->heavy ? HEAVY_VMAX : MALLET_VMAX, amax = m->heavy ? HEAVY_AMAX : MALLET_AMAX;
    V2 tgt = zone_clamp(&m->zone, m->target);
    V2 vd = v2_scale(v2_sub(tgt, m->p), 26.0f);
    cap_speed(&vd, vmax);
    if (m->lunge_t > 0) {
        vd = v2_scale(m->lunge_dir, LUNGE_V);
        amax *= 3;
    }
    V2 dv = v2_sub(vd, m->v);
    cap_speed(&dv, amax * H_SUB);
    m->v = v2_add(m->v, dv);
    V2 p = v2_add(m->p, v2_scale(m->v, H_SUB));
    p = zone_clamp(&m->zone, p);
    push_out(&p, NULL, m->r, NULL);
    // before the start the pucks sit fast on their dots: mallets warm up round them
    for (int i = 0; i < MAX_PUCKS && g_ph.held; i++) {
        V2 d = v2_sub(p, g_ph.puck[i].p);
        float l = v2_len(d), R = m->r + PUCK_R;
        if (g_ph.puck[i].live && l < R && l > 1e-6f) p = v2_add(g_ph.puck[i].p, v2_scale(d, R / l));
    }
    m->p1 = p;
    m->v = v2_scale(v2_sub(p, m->p0), 1.0f / H_SUB);
}

// ---------------------------------------------------------------- pucks

void puck_place(int i, V2 p, V2 v) {
    Puck* P = &g_ph.puck[i];
    memset(P, 0, sizeof *P);
    P->live = true;
    P->p = p;
    P->v = v;
    P->last_touch = P->rival_touch = -1;
}

static void touch(Puck* P, int mi) {
    if (P->last_touch == mi) return;
    P->rival_touch = P->last_touch;
    P->last_touch = mi;
}

void phys_reset(void) {
    memset(g_ph.puck, 0, sizeof g_ph.puck);
    g_ph.nev = 0;
    g_ph.ev_dropped = 0;
    g_ph.iter_cap_hits = 0;
}

bool phys_inside(V2 p, float r) {
    const float eps = 2e-3f;
    float ax = fabsf(p.x), az = fabsf(p.z);
    bool corner_ok = !(ax > HL - CORNER_R && az > HW - CORNER_R && v2_len(v2(ax - (HL - CORNER_R), az - (HW - CORNER_R))) > CORNER_R - r + eps);
    if (ax <= HL - r + eps && az <= HW - r + eps && corner_ok) return true;
    // in a goal mouth: clear of the posts, inside the slot walls once past the rail line
    for (int g = 0; g < g_ph.t.ngoal; g++) {
        const Goal* G = &g_ph.t.goal[g];
        V2 d = v2_sub(p, G->c);
        float out = v2_dot(d, G->out), lat = fabsf(v2_cross(G->out, d));
        if (lat >= G->hw || out < -r - eps || out > POCKET_D - r + eps) continue;
        if (v2_len(v2(out, lat - G->hw)) < r - eps) continue;
        if (out > 0 && lat > G->hw - r + eps) continue;
        return true;
    }
    return false;
}

// sum of the normals of every rail, post or bumper the circle is touching
static bool touching(V2 p, float r, V2* nsum) {
    const Table* t = &g_ph.t;
    bool hit = false;
    *nsum = v2(0, 0);
    for (int i = 0; i < t->nwall; i++) {
        const Wall* w = &t->wall[i];
        float d = v2_dot(v2_sub(p, w->a), w->n);
        if (d > r + 2e-3f || d < -r) continue;
        V2 ab = v2_sub(w->b, w->a);
        float s = v2_dot(v2_sub(p, w->a), ab) / v2_dot(ab, ab);
        if (s < 0 || s > 1) continue;
        *nsum = v2_add(*nsum, w->n);
        hit = true;
    }
    for (int i = 0; i < t->npost; i++) {
        V2 d = v2_sub(p, t->post[i]);
        if (v2_len(d) > r + 2e-3f) continue;
        *nsum = v2_add(*nsum, v2_norm(d));
        hit = true;
    }
    for (int i = 0; i < t->nbump; i++) {
        V2 d = v2_sub(p, t->bump[i].c);
        if (v2_len(d) > r + t->bump[i].r + 2e-3f) continue;
        *nsum = v2_add(*nsum, v2_norm(d));
        hit = true;
    }
    return hit;
}

static void resolve_mallet(Puck* P, int pi, int mi, float t) {
    Mallet* m = &g_ph.mal[mi];
    V2 mp = mal_at(m, t), mv = mal_vel(m);
    V2 n = v2_norm(v2_sub(P->p, mp));
    V2 w = v2_sub(P->v, mv);
    float vn = v2_dot(w, n);
    if (vn >= 0) return;
    V2 wn;
    if (touching(P->p, PUCK_R, &wn) && v2_dot(v2_norm(wn), n) < -0.05f) {
        // pressed into a rail: the puck squirts out along it instead of rattling in place
        V2 tan = v2_norm(v2_perp(wn));
        if (v2_dot(tan, n) < 0) tan = v2_scale(tan, -1);
        if (fabsf(v2_dot(tan, n)) < 0.05f && v2_dot(tan, mv) < 0) tan = v2_scale(tan, -1);
        float sp = clampf(v2_len(mv) * 1.1f + 0.3f, 0.4f, 5.0f);
        P->v = v2_add(v2_scale(tan, sp), v2_scale(v2_norm(wn), 0.25f));
        touch(P, mi);
        ev_push(EV_SQUEEZE, pi, mi, -1, P->p, n, sp);
        return;
    }
    float e = m->heavy ? 0.93f : 0.80f;
    // tangential grip: a slicing strike carries some of the mallet's sideways motion
    V2 wt = v2_sub(w, v2_scale(n, vn));
    w = v2_add(v2_scale(wt, 0.86f), v2_scale(n, -e * vn));
    float push = maxf(0, v2_dot(mv, n));
    float boost = m->heavy ? 0.38f : (m->lunge_t > 0 ? 0.2f : 0);
    P->v = v2_add(v2_add(mv, w), v2_scale(n, boost * push));
    cap_speed(&P->v, PUCK_MAX);
    touch(P, mi);
    P->spin += v2_cross(n, mv) * 6;
    ev_push(EV_MALLET, pi, mi, -1, v2_add(mp, v2_scale(n, m->r)), n, -vn);
}

static void substep(void) {
    Table* T = &g_ph.t;
    for (int i = 0; i < g_ph.nmal; i++) mallet_move(&g_ph.mal[i]);
    if (g_ph.held) {
        for (int i = 0; i < g_ph.nmal; i++) g_ph.mal[i].p = g_ph.mal[i].p1;
        return;
    }
    float t = 0;
    int iter = 0;
    for (; iter < ITER_CAP && t < H_SUB; iter++) {
        float best = H_SUB - t;
        int kind = -1, pi = -1, idx = -1;
        for (int i = 0; i < MAX_PUCKS; i++) {
            Puck* P = &g_ph.puck[i];
            if (!P->live) continue;
            float tt;
            for (int k = 0; k < T->nwall; k++)
                if ((tt = toi_wall(P->p, P->v, &T->wall[k], PUCK_R, best)) >= 0 && tt < best) best = tt, kind = EV_RAIL, pi = i, idx = k;
            for (int k = 0; k < T->npost; k++)
                if ((tt = toi_circle(P->p, P->v, T->post[k], v2(0, 0), PUCK_R, best)) >= 0 && tt < best) best = tt, kind = EV_POST, pi = i, idx = k;
            for (int k = 0; k < T->nbump; k++)
                if ((tt = toi_circle(P->p, P->v, T->bump[k].c, v2(0, 0), PUCK_R + T->bump[k].r, best)) >= 0 && tt < best)
                    best = tt, kind = EV_BUMPER, pi = i, idx = k;
            for (int k = 0; k < g_ph.nmal; k++) {
                Mallet* m = &g_ph.mal[k];
                if ((tt = toi_circle(P->p, P->v, mal_at(m, t), mal_vel(m), PUCK_R + m->r, best)) >= 0 && tt < best)
                    best = tt, kind = EV_MALLET, pi = i, idx = k;
            }
            for (int k = i + 1; k < MAX_PUCKS; k++) {
                Puck* Q = &g_ph.puck[k];
                if (!Q->live) continue;
                if ((tt = toi_circle(P->p, P->v, Q->p, Q->v, PUCK_R * 2, best)) >= 0 && tt < best) best = tt, kind = EV_PUCK, pi = i, idx = k;
            }
        }
        for (int i = 0; i < MAX_PUCKS; i++)
            if (g_ph.puck[i].live) g_ph.puck[i].p = v2_add(g_ph.puck[i].p, v2_scale(g_ph.puck[i].v, best));
        t += best;
        if (kind < 0) break;
        Puck* P = &g_ph.puck[pi];
        switch (kind) {
            case EV_RAIL: {
                Wall* w = &T->wall[idx];
                float vn = -v2_dot(P->v, w->n);
                bounce(&P->v, w->n, w->e, 0.02f);
                P->spin *= 0.7f;
                ev_push(EV_RAIL, pi, -1, -1, v2_sub(P->p, v2_scale(w->n, PUCK_R)), w->n, vn);
                break;
            }
            case EV_POST: {
                V2 n = v2_norm(v2_sub(P->p, T->post[idx]));
                float vn = -v2_dot(P->v, n);
                bounce(&P->v, n, E_POST, 0.05f);
                ev_push(EV_POST, pi, -1, -1, T->post[idx], n, vn);
                break;
            }
            case EV_BUMPER: {
                V2 n = v2_norm(v2_sub(P->p, T->bump[idx].c));
                float vn = -v2_dot(P->v, n);
                bounce(&P->v, n, E_BUMP, 0);
                // bumpers kick back so a dying puck never rests against one
                if (v2_dot(P->v, n) < 1.2f) P->v = v2_add(P->v, v2_scale(n, 1.2f - v2_dot(P->v, n)));
                cap_speed(&P->v, PUCK_MAX);
                ev_push(EV_BUMPER, pi, -1, idx, v2_sub(P->p, v2_scale(n, PUCK_R)), n, vn);
                break;
            }
            case EV_MALLET: resolve_mallet(P, pi, idx, t); break;
            case EV_PUCK: {
                Puck* Q = &g_ph.puck[idx];
                V2 n = v2_norm(v2_sub(Q->p, P->p));
                float vn = v2_dot(v2_sub(P->v, Q->v), n);
                if (vn > 0) {
                    float j = (1 + E_PUCK) * 0.5f * vn;
                    P->v = v2_sub(P->v, v2_scale(n, j));
                    Q->v = v2_add(Q->v, v2_scale(n, j));
                    // trading normal speed can stack on a puck's own sideways speed
                    cap_speed(&P->v, PUCK_MAX);
                    cap_speed(&Q->v, PUCK_MAX);
                    ev_push(EV_PUCK, pi, -1, idx, v2_add(P->p, v2_scale(n, PUCK_R)), n, vn);
                }
                break;
            }
        }
    }
    if (iter >= ITER_CAP && t < H_SUB) {
        g_ph.iter_cap_hits++;
        for (int i = 0; i < MAX_PUCKS; i++)
            if (g_ph.puck[i].live) g_ph.puck[i].p = v2_add(g_ph.puck[i].p, v2_scale(g_ph.puck[i].v, H_SUB - t));
    }
    for (int i = 0; i < g_ph.nmal; i++) g_ph.mal[i].p = g_ph.mal[i].p1;

    // settle anything left touching: rails first, then mallets yield to a pinned puck
    for (int i = 0; i < MAX_PUCKS; i++) {
        Puck* P = &g_ph.puck[i];
        if (!P->live) continue;
        push_out(&P->p, &P->v, PUCK_R, NULL);
        for (int k = 0; k < g_ph.nmal; k++) {
            Mallet* m = &g_ph.mal[k];
            V2 d = v2_sub(P->p, m->p);
            float l = v2_len(d), R = PUCK_R + m->r;
            if (l >= R) continue;
            V2 n = l > 1e-6f ? v2_scale(d, 1 / l) : v2(1, 0);
            P->p = v2_add(m->p, v2_scale(n, R));
            V2 wn = v2(0, 0);
            if (push_out(&P->p, NULL, PUCK_R, &wn)) {
                // squeezed against the rail: the puck squirts out along it and the mallet stops
                V2 tan = v2_norm(v2_perp(wn));
                if (v2_dot(tan, v2_sub(P->p, m->p)) < 0) tan = v2_scale(tan, -1);
                float sp = clampf(v2_len(m->v) * 1.1f, 0.4f, 5.0f);
                P->v = v2_add(v2_scale(tan, sp), v2_scale(v2_norm(wn), 0.2f));
                d = v2_sub(P->p, m->p);
                l = v2_len(d);
                n = l > 1e-6f ? v2_scale(d, 1 / l) : n;
                m->p = v2_sub(P->p, v2_scale(n, R));
                float into = v2_dot(m->v, n);
                if (into > 0) m->v = v2_sub(m->v, v2_scale(n, into));
                ev_push(EV_SQUEEZE, i, k, -1, P->p, n, sp);
            } else {
                float wn2 = v2_dot(v2_sub(P->v, m->v), n);
                if (wn2 < 0) P->v = v2_sub(P->v, v2_scale(n, wn2));
            }
            cap_speed(&P->v, PUCK_MAX);
        }
        for (int k = i + 1; k < MAX_PUCKS; k++) {
            Puck* Q = &g_ph.puck[k];
            if (!Q->live) continue;
            V2 d = v2_sub(Q->p, P->p);
            float l = v2_len(d);
            if (l >= PUCK_R * 2) continue;
            V2 n = l > 1e-6f ? v2_scale(d, 1 / l) : v2(0, 1);
            float o = (PUCK_R * 2 - l) * 0.5f;
            P->p = v2_sub(P->p, v2_scale(n, o));
            Q->p = v2_add(Q->p, v2_scale(n, o));
            push_out(&P->p, &P->v, PUCK_R, NULL);
            push_out(&Q->p, &Q->v, PUCK_R, NULL);
        }
    }

    // last word: a mallet still overlapping a puck steps back out, so nothing ever interpenetrates
    for (int i = 0; i < MAX_PUCKS; i++) {
        Puck* P = &g_ph.puck[i];
        if (!P->live) continue;
        for (int k = 0; k < g_ph.nmal; k++) {
            Mallet* m = &g_ph.mal[k];
            V2 d = v2_sub(m->p, P->p);
            float l = v2_len(d), R = PUCK_R + m->r;
            if (l >= R) continue;
            V2 n = l > 1e-6f ? v2_scale(d, 1 / l) : v2(-1, 0);
            m->p = v2_add(P->p, v2_scale(n, R));
            float into = v2_dot(m->v, n);
            if (into < 0) m->v = v2_sub(m->v, v2_scale(n, into));
        }
    }

    float glide = expf(-g_glide * H_SUB);
    for (int i = 0; i < MAX_PUCKS; i++) {
        Puck* P = &g_ph.puck[i];
        if (!P->live) continue;
        P->v = v2_scale(P->v, glide);
        float sp = v2_len(P->v);
        if (sp > 1e-5f) P->v = v2_scale(P->v, maxf(0, sp - DRAG * H_SUB) / sp);
        P->ang += P->spin * H_SUB;
        P->spin *= expf(-1.5f * H_SUB);
        for (int g = 0; g < T->ngoal; g++) {
            Goal* G = &T->goal[g];
            V2 d = v2_sub(P->p, G->c);
            if (v2_dot(d, G->out) > PUCK_R * 0.8f && fabsf(v2_cross(G->out, d)) < G->hw) {
                P->live = false;
                P->sinking = true;
                P->goal = g;
                P->y = 0;
                P->vy = 0;
                ev_push(EV_GOAL, i, P->last_touch, g, P->p, G->out, v2_len(P->v));
                break;
            }
        }
    }
    for (int i = 0; i < g_ph.nmal; i++) {
        Mallet* m = &g_ph.mal[i];
        if (m->lunge_t > 0) m->lunge_t -= H_SUB;
    }
}

// a puck that dies where nobody can reach it drifts on the air film toward the nearest mallet;
// one that dies in a goal mouth drops in
static void keep_alive(void) {
    for (int i = 0; i < MAX_PUCKS; i++) {
        Puck* P = &g_ph.puck[i];
        if (!P->live) continue;
        if (v2_len(P->v) < ALIVE_V) P->slow_t += DT;
        else P->slow_t = 0;
        if (P->slow_t < 1.0f) continue;
        for (int g = 0; g < g_ph.t.ngoal; g++) {
            Goal* G = &g_ph.t.goal[g];
            V2 d = v2_sub(P->p, G->c);
            if (v2_dot(d, G->out) > -PUCK_R * 1.2f && fabsf(v2_cross(G->out, d)) < G->hw - PUCK_R * 0.5f) {
                P->v = v2_add(P->v, v2_scale(G->out, 0.5f * DT));
                goto next;
            }
        }
        {
            bool reach = false;
            int nearest = -1;
            float nd = 1e9f;
            for (int k = 0; k < g_ph.nmal; k++) {
                Mallet* m = &g_ph.mal[k];
                if (zone_contains(&m->zone, P->p, m->r + PUCK_R - 0.01f)) reach = true;
                float d = v2_len(v2_sub(zone_centroid(&m->zone), P->p));
                if (d < nd) nd = d, nearest = k;
            }
            if (!reach && nearest >= 0) {
                V2 dir = v2_norm(v2_sub(zone_centroid(&g_ph.mal[nearest].zone), P->p));
                P->v = v2_add(P->v, v2_scale(dir, 0.6f * DT));
            }
        }
    next:;
    }
}

void phys_step(void) {
    g_ph.nev = 0;
    for (int s = 0; s < SUB; s++) substep();
    if (!g_ph.held) keep_alive();
    for (int i = 0; i < g_ph.nmal; i++) {
        Mallet* m = &g_ph.mal[i];
        if (m->lunge_cd > 0) m->lunge_cd -= DT;
        if (m->hit_cd > 0) m->hit_cd -= DT;
    }
}
