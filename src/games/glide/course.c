// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// course: surveys the island through world queries and lays a ring course around it.
// nothing here assumes a particular terrain; landmarks come from world_spot and every
// height is re-derived from world_island_height so the course follows island changes.
#include "glide_int.h"
#include "../../core/audio.h"
#include "../../core/mem.h"
#include "../../core/test.h"

#include <stdio.h>

GlCourse gC;

// per control point attributes (parallel to gC.pt)
static u8 s_isring[GL_MAX_PTS], s_kind[GL_MAX_PTS], s_tag[GL_MAX_PTS], s_fixed[GL_MAX_PTS];
static float s_rad[GL_MAX_PTS];
static int s_pt_line[GL_MAX_PTS];

float gl_ground(float x, float z) {
    float h = world_island_height(x, z);
    return h > 0 ? h : 0;
}

static float ang_of(V3 p) { return atan2f(p.z - gC.center.z, p.x - gC.center.x); }
static float rad_of(V3 p) { return sqrtf((p.x - gC.center.x) * (p.x - gC.center.x) + (p.z - gC.center.z) * (p.z - gC.center.z)); }
static V3 polar(float th, float r, float y) { return v3(gC.center.x + cosf(th) * r, y, gC.center.z + sinf(th) * r); }

#define MIN_LOOP_R 36.0f   // keeps the loop flyable even around a tiny island
#define MIN_GAP    24.0f   // closest two control points may sit
static float loop_r(float th, float off) { return maxf(gl_shore_r(th) + off, MIN_LOOP_R); }

float gl_shore_r(float th) {
    float f = th / TAU_F * GL_SHORE_N;
    f = fmodf(f, (float)GL_SHORE_N);
    if (f < 0) f += GL_SHORE_N;
    int i = (int)f;
    float t = f - i;
    return lerpf(gC.shore[i % GL_SHORE_N], gC.shore[(i + 1) % GL_SHORE_N], t);
}

static void survey(void) {
    double sx = 0, sz = 0;
    int n = 0;
    float hmax = 0;
    for (int j = 0; j <= 96; j++)
        for (int i = 0; i <= 96; i++) {
            float x = -144 + i * 3.0f, z = -144 + j * 3.0f;
            float h = world_island_height(x, z);
            if (h > 0.05f) { sx += x; sz += z; n++; hmax = maxf(hmax, h); }
        }
    gC.center = n ? v3((float)(sx / n), 0, (float)(sz / n)) : v3(0, 0, 0);
    gC.hmax = hmax;
    float raw[GL_SHORE_N];
    for (int a = 0; a < GL_SHORE_N; a++) {
        float th = TAU_F * a / GL_SHORE_N, last = 6;
        for (float r = 0; r < 176; r += 1.5f)
            if (world_island_height(gC.center.x + cosf(th) * r, gC.center.z + sinf(th) * r) > 0.0f) last = r;
        raw[a] = last;
    }
    gC.island_r = 0;
    for (int a = 0; a < GL_SHORE_N; a++) {
        // widen by the neighbours so chords between samples stay off the coast
        float m = maxf(raw[a], maxf(raw[(a + 1) % GL_SHORE_N], raw[(a + GL_SHORE_N - 1) % GL_SHORE_N]));
        gC.shore[a] = m;
        gC.island_r = maxf(gC.island_r, m);
    }
    gC.ceiling = maxf(gC.hmax + 34.0f, 64.0f);
    for (int i = 0; i < SPOT_COUNT; i++) gC.spot[i] = world_spot(i);
    gC.lighthouse = gC.spot[SPOT_LIGHTHOUSE];
}

// ---------------------------------------------------------------- control polygon

static bool is_coastal(int spot) {
    V3 p = gC.spot[spot];
    if (world_island_height(p.x, p.z) <= 0.15f) return true;   // in the water (pier end, bay)
    float r = rad_of(p), R = gl_shore_r(ang_of(p));
    return r > 0.6f * R;
}

static V3 outward(V3 p) {
    V3 o = v3(p.x - gC.center.x, 0, p.z - gC.center.z);
    float l = v3_len(o);
    return l > 0.5f ? v3_scale(o, 1.0f / l) : v3(1, 0, 0);
}

static void insert_pt(int at, V3 p, bool ring, int kind, int tag, float radius) {
    if (gC.npts >= GL_MAX_PTS) return;
    for (int i = gC.npts; i > at; i--) {
        gC.pt[i] = gC.pt[i - 1];
        s_isring[i] = s_isring[i - 1]; s_kind[i] = s_kind[i - 1]; s_tag[i] = s_tag[i - 1];
        s_rad[i] = s_rad[i - 1]; s_fixed[i] = s_fixed[i - 1];
    }
    gC.pt[at] = p;
    s_isring[at] = ring; s_kind[at] = (u8)kind; s_tag[at] = (u8)tag; s_rad[at] = radius; s_fixed[at] = 0;
    gC.npts++;
}

// ---------------------------------------------------------------- route search

typedef struct { V3 p; u8 kind, tag; bool coastal; float radius; } Lm;
typedef struct { V3 p; u8 ring, kind, tag, fixed; float radius; } RPt;
static Lm s_lm[SPOT_COUNT];
static RPt s_route[GL_MAX_PTS];
static int s_nroute;
static const char* TAGN[TAG_COUNT] = {"-", "beach", "pier", "bay", "hill", "plaza", "lighthouse", "coast"};

static void route_add(V3 p, bool ring, int kind, int tag, float radius, bool fixed) {
    if (s_nroute >= GL_MAX_PTS - 16) return;
    RPt* r = &s_route[s_nroute++];
    r->p = p; r->ring = ring; r->kind = (u8)kind; r->tag = (u8)tag; r->fixed = fixed; r->radius = radius;
}

// shoreline arc between two coastal points, taking the shorter way around
static void coast_arc(V3 a, V3 b, float phase, int* counter) {
    float tha = ang_of(a), thb = ang_of(b);
    float delta = wrap_pi(thb - tha);
    int steps = (int)(fabsf(delta) / 0.27f);
    // ease the radius toward gates that stick out past the coast so the loop never spikes
    float ra = maxf(rad_of(a), loop_r(tha, 12.0f)), rb = maxf(rad_of(b), loop_r(thb, 12.0f));
    for (int k = 1; k < steps; k++) {
        float t = (float)k / steps;
        float th = tha + delta * t;
        float r = maxf(loop_r(th, 12.0f), lerpf(ra, rb, smoothstep(0, 1, t)) * (1.0f - 0.08f * sinf(PI_F * t)));
        float y = 8.5f + 3.5f * sinf((float)(*counter)++ * 1.7f + phase);
        route_add(polar(th, r, y), false, RK_NORMAL, TAG_COAST, GL_RING_R, false);
    }
}

static void build_route(const int* order, int n, float phase) {
    s_nroute = 0;
    int counter = 0;
    const Lm* prev = &s_lm[0];
    for (int i = 0; i <= n; i++) {
        const Lm* cur = i < n ? &s_lm[order[i]] : &s_lm[0];
        if (prev->coastal && cur->coastal) coast_arc(prev->p, cur->p, phase, &counter);
        route_add(cur->p, true, cur->kind, cur->tag, cur->radius, true);
        prev = cur;
    }
}

static bool cross_xz(V3 a, V3 b, V3 c, V3 d) {
    float d1 = (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x);
    float d2 = (b.x - a.x) * (d.z - a.z) - (b.z - a.z) * (d.x - a.x);
    float d3 = (d.x - c.x) * (a.z - c.z) - (d.z - c.z) * (a.x - c.x);
    float d4 = (d.x - c.x) * (b.z - c.z) - (d.z - c.z) * (b.x - c.x);
    return d1 * d2 < 0 && d3 * d4 < 0;
}

// lower is better: no self crossings, no hairpins, go around the island, climb before diving
static float score_route(const int* order, int n) {
    int m = s_nroute;
    float pen = 0, L = 0, wind = 0;
    for (int i = 0; i < m; i++) {
        V3 a = s_route[i].p, b = s_route[(i + 1) % m].p;
        L += v3_dist_xz(a, b);
        wind += wrap_pi(ang_of(b) - ang_of(a));
        for (int j = i + 2; j < m; j++) {
            if (i == 0 && j == m - 1) continue;
            if (cross_xz(a, b, s_route[j].p, s_route[(j + 1) % m].p)) pen += 1000;
        }
        V3 pv = s_route[(i + m - 1) % m].p;
        V3 u = v3_norm(v3(a.x - pv.x, 0, a.z - pv.z)), w = v3_norm(v3(b.x - a.x, 0, b.z - a.z));
        float turn = acosf(clampf(v3_dot(u, w), -1, 1));
        float leg = minf(v3_dist_xz(pv, a), v3_dist_xz(a, b));
        float over = maxf(0, turn - 1.05f);
        pen += over * over * 300.0f * (30.0f / maxf(leg, 10.0f));
    }
    if (fabsf(wind) < PI_F) pen += 800;
    pen -= L * 0.05f;
    if (L > 1150) pen += (L - 1150) * 0.5f;
    for (int i = 0; i + 1 < n; i++)
        if (s_lm[order[i]].tag == TAG_HILL && s_lm[order[i + 1]].tag == TAG_PLAZA) pen -= 40;
    return pen;
}

static bool next_perm(int* a, int n) {
    int i = n - 2;
    while (i >= 0 && a[i] >= a[i + 1]) i--;
    if (i < 0) return false;
    int j = n - 1;
    while (a[j] <= a[i]) j--;
    int t = a[i]; a[i] = a[j]; a[j] = t;
    for (int l = i + 1, r = n - 1; l < r; l++, r--) { t = a[l]; a[l] = a[r]; a[r] = t; }
    return true;
}

static void layout(u32 seed) {
    Rng rng = {seed * 747796405u + 2891336453u};
    float phase = rng_range(&rng, 0, TAU_F);
    V3 lh = gC.lighthouse;

    // landmark gates: the finish beside the lighthouse tower on its sea side, then the rest
    V3 o = outward(lh);
    int n = 0;
    s_lm[n++] = (Lm){v3_add(v3_add(lh, v3_scale(o, 9.5f)), v3(0, 7.0f, 0)), RK_FINISH, TAG_LIGHTHOUSE, true, 6.0f};
    for (int s = 0; s < SPOT_COUNT; s++) {
        if (s == SPOT_LIGHTHOUSE) continue;
        V3 p = gC.spot[s], q = p;
        Lm l = {q, RK_NORMAL, TAG_COAST, is_coastal(s), GL_RING_R};
        switch (s) {
            case SPOT_BEACH: q.y = p.y + 6.2f; l.tag = TAG_BEACH; break;
            case SPOT_PIER_END: q = v3_add(p, v3_scale(outward(p), 13.0f)); q.y = maxf(p.y + 5.0f, 6.4f); l.tag = TAG_PIER; break;
            case SPOT_BAY: q.y = 6.6f; l.kind = RK_BOOST; l.tag = TAG_BAY; break;
            case SPOT_HILLTOP: q.y = p.y + 9.5f; l.tag = TAG_HILL; break;
            case SPOT_PLAZA: q.y = p.y + 7.0f; l.tag = TAG_PLAZA; break;
        }
        l.p = q;
        if (v3_dist_xz(q, s_lm[0].p) < MIN_GAP) { test_log("glide: landmark %s sits on the finish gate, skipped", TAGN[l.tag]); continue; }
        s_lm[n++] = l;
    }
    // try every visiting order, with and without the bay: a lagoon pass between headlands is
    // worth a detour, an out-and-back hairpin to open sea is not, and the score tells them apart
    int bay = -1;
    for (int i = 1; i < n; i++)
        if (s_lm[i].tag == TAG_BAY) bay = i;
    int order[SPOT_COUNT] = {0}, best[SPOT_COUNT] = {0}, best_n = 0;
    float best_score = 1e30f;
    int tried = 0;
    for (int with_bay = 0; with_bay <= (bay >= 0); with_bay++) {
        int m = 0;
        for (int i = 1; i < n; i++)
            if (i != bay || with_bay) order[m++] = i;
        do {
            build_route(order, m, phase);
            float sc = score_route(order, m) - (with_bay ? 60.0f : 0.0f);
            tried++;
            if (sc < best_score) { best_score = sc; memcpy(best, order, sizeof order); best_n = m; }
        } while (next_perm(order, m));
    }
    n = best_n + 1;
    build_route(best, n - 1, phase);
    char names[96] = "";
    for (int i = 0; i < n - 1; i++) {
        strncat(names, " ", sizeof names - strlen(names) - 1);
        strncat(names, TAGN[s_lm[best[i]].tag], sizeof names - strlen(names) - 1);
    }
    test_log("glide: route search tried %d orders, best score %.0f, order:%s", tried, best_score, names);

    // open-water gates (bay, pier) may slide inside their clear area to soften a hairpin
    for (int i = 0; i < s_nroute; i++) {
        RPt* q = &s_route[i];
        if (q->tag != TAG_BAY && q->tag != TAG_PIER) continue;
        V3 a = s_route[(i + s_nroute - 1) % s_nroute].p, b = s_route[(i + 1) % s_nroute].p;
        for (int it = 0; it < 8; it++) {
            V3 u = v3_norm(v3(q->p.x - a.x, 0, q->p.z - a.z)), w = v3_norm(v3(b.x - q->p.x, 0, b.z - q->p.z));
            if (acosf(clampf(v3_dot(u, w), -1, 1)) < 1.0f) break;
            V3 inside = v3_norm(v3_sub(w, u));
            V3 base = q->tag == TAG_BAY ? gC.spot[SPOT_BAY] : v3_add(gC.spot[SPOT_PIER_END], v3_scale(outward(gC.spot[SPOT_PIER_END]), 13.0f));
            V3 np = v3_add(q->p, v3_scale(inside, 2.5f));
            if (v3_dist_xz(np, base) > (q->tag == TAG_BAY ? 18.0f : 8.0f)) break;
            np.y = q->p.y;
            q->p = np;
        }
    }
    // spacing: landmarks win over filler, the finish gate always stays
    int kept = 0;
    for (int i = 0; i < s_nroute; i++) {
        RPt f = s_route[i];
        if (kept > 0 && v3_dist(f.p, s_route[kept - 1].p) < MIN_GAP) {
            RPt* prev = &s_route[kept - 1];
            bool f_wins = (f.fixed && !prev->fixed) || f.kind == RK_FINISH;
            if (prev->kind == RK_FINISH) f_wins = false;
            if (f_wins) *prev = f;
            else if (f.fixed) test_log("glide: dropped landmark %s (too close to the previous gate)", TAGN[f.tag]);
            continue;
        }
        s_route[kept++] = f;
    }
    while (kept > 2 && v3_dist(s_route[0].p, s_route[kept - 1].p) < MIN_GAP && !s_route[0].fixed) {
        memmove(s_route, s_route + 1, sizeof(RPt) * (kept - 1));
        kept--;
    }
    s_nroute = kept;
    gC.npts = 0;
    for (int i = 0; i < s_nroute && gC.npts < GL_MAX_PTS; i++) {
        int k = gC.npts++;
        gC.pt[k] = s_route[i].p;
        s_isring[k] = s_route[i].ring; s_kind[k] = s_route[i].kind; s_tag[k] = s_route[i].tag;
        s_rad[k] = s_route[i].radius; s_fixed[k] = s_route[i].fixed;
    }
    // overall direction around the island, for the victory circle
    float wind = 0;
    for (int i = 0; i < gC.npts; i++) wind += wrap_pi(ang_of(gC.pt[(i + 1) % gC.npts]) - ang_of(gC.pt[i]));
    gC.dir = wind >= 0 ? 1 : -1;
}

// fillers become rings at a steady cadence; one long coastal straight gets a boost ring
static void assign_rings(void) {
    int n = gC.npts;
    float since = 0;
    for (int i = 0; i < n; i++) {
        since += v3_dist(gC.pt[(i + n - 1) % n], gC.pt[i]);
        if (s_isring[i]) { since = 0; continue; }
        float to_next = 0;
        for (int j = 1; j < n; j++) {
            to_next += v3_dist(gC.pt[(i + j - 1) % n], gC.pt[(i + j) % n]);
            if (s_isring[(i + j) % n]) break;
        }
        if (since >= 34.0f && to_next >= 22.0f) { s_isring[i] = 1; since = 0; }
    }
    V3 bay = gC.spot[SPOT_BAY];
    int best = -1;
    float best_score = 0;
    for (int k = 0; k < n; k++) {
        if (!s_isring[k] || s_tag[k] != TAG_COAST || s_kind[k] != RK_NORMAL) continue;
        V3 a = gC.pt[(k + n - 1) % n], b = gC.pt[(k + 1) % n];
        V3 u = v3_norm(v3_sub(gC.pt[k], a)), w = v3_norm(v3_sub(b, gC.pt[k]));
        float score = v3_dist_xz(gC.pt[k], bay) * v3_dot(u, w);
        if (score > best_score) { best_score = score; best = k; }
    }
    if (best >= 0 && best_score > 40.0f) s_kind[best] = RK_BOOST;
}

// split long legs so the spline hugs the coast instead of cutting chords across land
static void subdivide(void) {
    for (int pass = 0; pass < 3; pass++)
        for (int i = 0; i < gC.npts && gC.npts < GL_MAX_PTS; i++) {
            int j = (i + 1) % gC.npts;
            V3 a = gC.pt[i], b = gC.pt[j];
            if (v3_dist(a, b) <= 44.0f) continue;
            V3 m = v3_lerp(a, b, 0.5f);
            bool coast = s_tag[i] == TAG_COAST || s_tag[j] == TAG_COAST || s_tag[i] == TAG_LIGHTHOUSE;
            if (coast) {
                float ra = rad_of(a), rb = rad_of(b);
                float th = ang_of(a) + wrap_pi(ang_of(b) - ang_of(a)) * 0.5f;
                float r = maxf((ra + rb) * 0.5f, loop_r(th, 10.0f));
                if (ra > 0.55f * gl_shore_r(ang_of(a)) && rb > 0.55f * gl_shore_r(ang_of(b))) m = polar(th, r, m.y);
            }
            insert_pt(i + 1, m, false, RK_NORMAL, TAG_COAST, GL_RING_R);
            i++;
        }
}

// ---------------------------------------------------------------- spline

static V3 cr(V3 p0, V3 p1, V3 p2, V3 p3, float t) {
    float t01 = sqrtf(v3_dist(p0, p1) + 0.01f), t12 = sqrtf(v3_dist(p1, p2) + 0.01f), t23 = sqrtf(v3_dist(p2, p3) + 0.01f);
    V3 m1 = v3_scale(v3_add(v3_sub(v3_scale(v3_sub(p1, p0), 1.0f / t01), v3_scale(v3_sub(p2, p0), 1.0f / (t01 + t12))),
                            v3_scale(v3_sub(p2, p1), 1.0f / t12)), t12);
    V3 m2 = v3_scale(v3_add(v3_sub(v3_scale(v3_sub(p2, p1), 1.0f / t12), v3_scale(v3_sub(p3, p1), 1.0f / (t12 + t23))),
                            v3_scale(v3_sub(p3, p2), 1.0f / t23)), t12);
    float t2 = t * t, t3 = t2 * t;
    return v3_add(v3_add(v3_scale(p1, 2 * t3 - 3 * t2 + 1), v3_scale(m1, t3 - 2 * t2 + t)),
                  v3_add(v3_scale(p2, -2 * t3 + 3 * t2), v3_scale(m2, t3 - t2)));
}

static void build_line(void) {
    int n = gC.npts, k = 0;
    for (int i = 0; i < n; i++) {
        V3 p0 = gC.pt[(i + n - 1) % n], p1 = gC.pt[i], p2 = gC.pt[(i + 1) % n], p3 = gC.pt[(i + 2) % n];
        int steps = clampi((int)(v3_dist(p1, p2) / 1.6f) + 1, 2, 64);
        s_pt_line[i] = k;
        for (int s = 0; s < steps && k < GL_LINE_MAX; s++) gC.line[k++] = cr(p0, p1, p2, p3, (float)s / steps);
    }
    gC.nline = k;
    gC.line_s[0] = 0;
    for (int i = 0; i < k; i++) gC.line_s[i + 1] = gC.line_s[i] + v3_dist(gC.line[i], gC.line[(i + 1) % k]);
    gC.lap_len = gC.line_s[k];
}

float gl_wrap_s(float s) {
    float L = gC.lap_len;
    s = fmodf(s, L);
    return s < 0 ? s + L : s;
}

static int seg_of(float s) {
    int lo = 0, hi = gC.nline - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) >> 1;
        if (gC.line_s[mid] <= s) lo = mid;
        else hi = mid - 1;
    }
    return lo;
}

V3 gl_line_at(float s) {
    s = gl_wrap_s(s);
    int i = seg_of(s);
    float len = gC.line_s[i + 1] - gC.line_s[i];
    float t = len > 1e-4f ? (s - gC.line_s[i]) / len : 0;
    return v3_lerp(gC.line[i], gC.line[(i + 1) % gC.nline], t);
}

V3 gl_line_dir(float s) { return v3_norm(v3_sub(gl_line_at(s + 2.0f), gl_line_at(s - 2.0f))); }

float gl_line_nearest(V3 p, float hint, float window) {
    int n = gC.nline;
    int i0 = seg_of(gl_wrap_s(hint - window));
    float best = 1e18f, best_s = hint, span = 0;
    for (int c = 0; c < n && span < window * 2 + 4; c++) {
        int i = (i0 + c) % n;
        V3 a = gC.line[i], b = gC.line[(i + 1) % n];
        V3 ab = v3_sub(b, a);
        float l2 = v3_dot(ab, ab);
        float t = l2 > 1e-6f ? saturate(v3_dot(v3_sub(p, a), ab) / l2) : 0;
        V3 q = v3_add(a, v3_scale(ab, t));
        V3 dq = v3_sub(p, q);
        float d2 = v3_dot(dq, dq);
        float seg = gC.line_s[i + 1] - gC.line_s[i];
        if (d2 < best) { best = d2; best_s = gC.line_s[i] + t * seg; }
        span += seg;
    }
    return gl_wrap_s(best_s);
}

float gl_updraft_lift(V3 p) {
    float lift = 0;
    for (int i = 0; i < gC.nup; i++) {
        const GlUpdraft* u = &gC.up[i];
        float dx = p.x - u->base.x, dz = p.z - u->base.z;
        float d = sqrtf(dx * dx + dz * dz);
        if (d > u->radius * 1.4f) continue;
        float f = 1.0f - smoothstep(u->radius * 0.45f, u->radius * 1.4f, d);
        float hf = 1.0f - smoothstep(u->top - 5.0f, u->top + 1.0f, p.y);
        lift += u->strength * f * hf;
    }
    return lift;
}

// ---------------------------------------------------------------- clearance

static bool in_clearing(float x, float z) {
    for (int i = 0; i < SPOT_COUNT; i++)
        if (i != SPOT_BAY && v3_dist_xz(gC.spot[i], v3(x, 0, z)) < world_spot_radius(i)) return true;
    return false;
}

// how high things stand at (x, z): treetops outside the clearings, lamp posts on the decks
static float canopy(float x, float z) {
    float top = -9;
    for (int i = 0; i < 5; i++) {
        float qx = x + (i == 1 ? 2.4f : i == 2 ? -2.4f : 0), qz = z + (i == 3 ? 2.4f : i == 4 ? -2.4f : 0);
        float h = world_island_height(qx, qz);
        if (h > 0.4f && !in_clearing(qx, qz)) h += world_surface(qx, qz) == SURF_WOOD ? 5.4f : lerpf(8.4f, 6.0f, smoothstep(4.0f, 9.0f, h));
        top = maxf(top, h);
    }
    return top;
}

static float req_y(float x, float z) {
    float h = world_island_height(x, z);
    return maxf(h > 0.2f ? h + 6.0f : maxf(h, 0) + 3.2f, canopy(x, z) + GL_HANG + 0.5f);
}

static void orient_rings(void) {
    int r = 0;
    for (int i = 0; i < gC.npts; i++) gC.pt_ring[i] = -1;
    for (int i = 0; i < gC.npts && r < GL_MAX_RINGS; i++) {
        if (!s_isring[i]) continue;
        GlRing* k = &gC.ring[r];
        int li = s_pt_line[i];
        V3 tan = v3_norm(v3_sub(gC.line[(li + 1) % gC.nline], gC.line[(li + gC.nline - 1) % gC.nline]));
        tan.y = clampf(tan.y, -0.32f, 0.32f);
        k->n = v3_norm(tan);
        k->a = v3_norm(v3_cross(v3(0, 1, 0), k->n));
        k->b = v3_cross(k->n, k->a);
        k->pos = gC.pt[i];
        // gates on hard corners get a wider mouth, like a hairpin on a race track
        V3 in = v3_norm(v3_sub(gC.line[li], gC.line[(li + gC.nline - 8) % gC.nline]));
        V3 out = v3_norm(v3_sub(gC.line[(li + 8) % gC.nline], gC.line[li]));
        float turn = acosf(clampf(v3_dot(in, out), -1, 1));
        k->radius = s_rad[i] * lerpf(1.0f, 1.4f, saturate((turn - 0.6f) / 0.8f));
        k->kind = s_kind[i];
        k->tag = s_tag[i];
        k->s = gC.line_s[li];
        gC.pt_ring[i] = r;
        r++;
    }
    gC.nrings = r;
}

static float ring_floor(const GlRing* k) {
    float g = 0, need = 0;
    for (int u = -2; u <= 2; u++)
        for (int w = -1; w <= 1; w++) {
            V3 p = v3_add(v3_add(k->pos, v3_scale(k->a, u * 0.5f * (k->radius + 0.8f))), v3_scale(k->n, w * 1.2f));
            g = maxf(g, world_island_height(p.x, p.z));
        }
    // the lower half of the tube stands clear of every treetop under it
    for (int i = 0; i <= 12; i++) {
        float an = PI_F * (1.0f + i / 12.0f);
        V3 p = v3_add(v3_scale(k->a, cosf(an) * k->radius), v3_scale(k->b, sinf(an) * k->radius));
        need = maxf(need, canopy(k->pos.x + p.x, k->pos.z + p.z) - p.y + k->radius * 0.06f + 0.4f);
    }
    float lift = g > 0.2f ? 2.0f : 1.0f;
    return maxf(maxf(g, 0) + k->radius * fabsf(k->b.y) + lift, need);
}

static void clearance(void) {
    for (int iter = 0; iter < 10; iter++) {
        build_line();
        orient_rings();
        bool changed = false;
        for (int i = 0; i < gC.npts; i++) {
            if (gC.pt_ring[i] < 0) continue;
            float need = ring_floor(&gC.ring[gC.pt_ring[i]]);
            if (gC.pt[i].y < need - 0.01f) { gC.pt[i].y = need; changed = true; }
        }
        // dives up to ~24 deg; climbs stay near 10 deg so they never require circling, which
        // walks the climb back along the course ahead of bluffs and the hilltop
        for (int pass = 0; pass < 4; pass++)
            for (int i = gC.npts - 1; i >= 0; i--) {
                int j = (i + 1) % gC.npts;
                float dxz = v3_dist_xz(gC.pt[i], gC.pt[j]), dy = gC.pt[j].y - gC.pt[i].y;
                if (dy < -0.45f * dxz) { gC.pt[j].y = gC.pt[i].y - 0.45f * dxz; changed = true; }
                else if (dy > 0.18f * dxz + 0.05f) { gC.pt[i].y = gC.pt[j].y - 0.18f * dxz; changed = true; }
            }
        // keep the line off the lighthouse tower
        V3 lh = gC.lighthouse;
        for (int i = 0; i < gC.npts; i++) {
            V3* p = &gC.pt[i];
            float dx = p->x - lh.x, dz = p->z - lh.z, d = sqrtf(dx * dx + dz * dz);
            if (d < GL_LH_R + 6.5f && p->y < lh.y + GL_LH_H + 2) {
                V3 o = d > 0.3f ? v3(dx / d, 0, dz / d) : outward(lh);
                *p = v3_add(v3(lh.x, p->y, lh.z), v3_scale(o, GL_LH_R + 6.6f));
                changed = true;
            }
        }
        for (int i = 0; i < gC.npts; i++) {
            int a = s_pt_line[i], b = i + 1 < gC.npts ? s_pt_line[i + 1] : gC.nline;
            float worst = 0;
            int wi = -1;
            for (int k = a; k < b; k++) {
                V3 q = gC.line[k];
                float def = req_y(q.x, q.z) - q.y;
                float dx = q.x - lh.x, dz = q.z - lh.z;
                if (dx * dx + dz * dz < (GL_LH_R + 3.0f) * (GL_LH_R + 3.0f) && q.y < lh.y + GL_LH_H + 1) def = maxf(def, 2.0f);
                if (def > worst) { worst = def; wi = k; }
            }
            if (worst < 0.25f || wi < 0) continue;
            int j = (i + 1) % gC.npts;
            float seg = v3_dist(gC.pt[i], gC.pt[j]);
            if (seg > 14.0f && gC.npts < GL_MAX_PTS) {
                V3 q = gC.line[wi];
                q.y = req_y(q.x, q.z) + 1.2f;
                insert_pt(i + 1, q, false, RK_NORMAL, TAG_COAST, GL_RING_R);
            } else {
                gC.pt[i].y += worst + 0.6f;
                gC.pt[j].y += worst + 0.6f;
            }
            changed = true;
            break;   // indices shifted; rebuild before looking further
        }
        if (!changed) return;
    }
    build_line();
    orient_rings();
}

// ---------------------------------------------------------------- features

static void place_updrafts(void) {
    gC.nup = 0;
    for (int i = 0; i < gC.nrings && gC.nup < GL_MAX_UP; i++) {
        GlRing* a = &gC.ring[(i + gC.nrings - 1) % gC.nrings];
        GlRing* b = &gC.ring[i];
        float dy = b->pos.y - a->pos.y;
        if (dy < 6.0f) continue;
        float s = a->s + gl_wrap_s(b->s - a->s) * 0.42f;
        V3 p = gl_line_at(s);
        GlUpdraft* u = &gC.up[gC.nup++];
        u->base = v3(p.x, gl_ground(p.x, p.z), p.z);
        u->radius = 11.0f;
        u->top = b->pos.y + 4.0f;
        u->strength = clampf(dy * 1.0f, 11.0f, 18.0f);
    }
}

static void place_stars(u32 seed) {
    Rng rng = {seed * 2246822519u + 3266489917u};
    gC.nstar = 0;
    for (int k = 0; k < 5 && gC.nstar < GL_MAX_STARS; k++) {
        float s = gC.lap_len * (0.2f + 0.16f * k) + rng_range(&rng, -6, 6);
        // stay clear of rings so stars are a choice, not a freebie
        for (int r = 0; r < gC.nrings; r++) {
            float ds = fabsf(gl_wrap_s(s - gC.ring[r].s + gC.lap_len * 0.5f) - gC.lap_len * 0.5f);
            if (ds < 12) s += 14;
        }
        V3 p = gl_line_at(s), d = gl_line_dir(s);
        V3 side = v3_norm(v3_cross(v3(0, 1, 0), d));
        if (v3_dot(side, outward(p)) < 0) side = v3_scale(side, -1);
        V3 q = (k & 1) ? v3_add(p, v3(0, 9.5f, 0)) : v3_add(p, v3_scale(side, 10.5f));
        q.y = maxf(q.y, gl_ground(q.x, q.z) + 4.5f);
        float dx = q.x - gC.lighthouse.x, dz = q.z - gC.lighthouse.z;
        if (dx * dx + dz * dz < 64) continue;
        GlStar* st = &gC.star[gC.nstar++];
        st->pos = q;
        st->respawn = 0;
        st->s = gl_wrap_s(s);
        st->phase = rng_range(&rng, 0, TAU_F);
    }
}

static void place_crowd(void) {
    gC.ncrowd = 0;
    V3 lh = gC.lighthouse;
    V3 in = v3_scale(outward(lh), -1);
    float base = atan2f(in.z, in.x);
    const GlRing* fin = &gC.ring[gC.nrings - 1];
    for (int k = 0; k < 40 && gC.ncrowd < GL_CROWD; k++) {
        float a = base + ((k % 9) - 4) * 0.34f;
        float r = 5.5f + (k / 9) * 2.2f;
        float x = lh.x + cosf(a) * r, z = lh.z + sinf(a) * r;
        float h = world_island_height(x, z);
        if (h < 0.35f) continue;
        float slope = fabsf(world_island_height(x + 0.8f, z) - world_island_height(x - 0.8f, z)) +
                      fabsf(world_island_height(x, z + 0.8f) - world_island_height(x, z - 0.8f));
        if (slope > 0.9f) continue;
        bool crowded = false;
        for (int j = 0; j < gC.ncrowd; j++)
            if (v3_dist_xz(gC.crowd_pos[j], v3(x, 0, z)) < 1.4f) crowded = true;
        if (crowded) continue;
        gC.crowd_pos[gC.ncrowd] = v3(x, h, z);
        gC.crowd_yaw[gC.ncrowd] = atan2f(fin->pos.x - x, fin->pos.z - z);
        gC.ncrowd++;
    }
}

static void build_map(void) {
    float ext = 40;
    for (int i = 0; i < gC.nline; i++) ext = maxf(ext, rad_of(gC.line[i]) + 8.0f);
    ext = maxf(ext, gC.island_r + 12.0f);
    gC.map_size = ext * 2;
    gC.map_x0 = gC.center.x - ext;
    gC.map_z0 = gC.center.z - ext;
    enum { R = GL_MAP_RES };
    static float hh[R * R];
    static u8 px[R * R * 4];
    for (int j = 0; j < R; j++)
        for (int i = 0; i < R; i++)
            hh[j * R + i] = world_island_height(gC.map_x0 + (i + 0.5f) / R * gC.map_size, gC.map_z0 + (j + 0.5f) / R * gC.map_size);
    float hm = maxf(gC.hmax, 1.0f);
    for (int j = 0; j < R; j++)
        for (int i = 0; i < R; i++) {
            float h = hh[j * R + i];
            float u = (i + 0.5f) / R * 2 - 1, v = (j + 0.5f) / R * 2 - 1, rr = sqrtf(u * u + v * v);
            float a = 1.0f;
            (void)rr;
            GXColor c;
            bool land = h > 0;
            if (!land) {
                c = color_lerp(rgb(52, 132, 210), rgb(96, 206, 220), smoothstep(-3.0f, 0.0f, h));
            } else {
                float sand = 1.0f - smoothstep(0.5f, 1.4f, h);
                c = color_lerp(rgb(110, 196, 92), rgb(244, 222, 170), sand);
                c = color_lerp(c, rgb(76, 156, 80), smoothstep(hm * 0.45f, hm * 0.95f, h) * 0.75f);
                // light from the top-left so relief reads at a glance
                float hl = hh[j * R + (i > 0 ? i - 1 : i)], hu = hh[(j > 0 ? j - 1 : j) * R + i];
                c = color_scale(c, clampf(1.0f + (h - hl + h - hu) * 0.10f, 0.78f, 1.15f));
            }
            int edge = 0;
            for (int k = 0; k < 4; k++) {
                int ni = i + (k == 0) - (k == 1), nj = j + (k == 2) - (k == 3);
                if (ni < 0 || nj < 0 || ni >= R || nj >= R) continue;
                if ((hh[nj * R + ni] > 0) != land) edge = 1;
            }
            if (edge) c = color_lerp(c, WHITE, 0.6f);
            u8* p = px + (j * R + i) * 4;
            p[0] = c.r; p[1] = c.g; p[2] = c.b;
            p[3] = (u8)(a * (land ? 255 : 150));
        }
    // bake the racing line in once so the hud never redraws it per frame
    for (int i = 0; i < gC.nline; i++) {
        V3 q = gC.line[i];
        float fxp = (q.x - gC.map_x0) / gC.map_size * R - 0.5f, fzp = (q.z - gC.map_z0) / gC.map_size * R - 0.5f;
        for (int dj = -2; dj <= 2; dj++)
            for (int di = -2; di <= 2; di++) {
                int xi = (int)floorf(fxp) + di, zj = (int)floorf(fzp) + dj;
                if (xi < 0 || zj < 0 || xi >= R || zj >= R) continue;
                float dd = sqrtf((xi - fxp) * (xi - fxp) + (zj - fzp) * (zj - fzp));
                float w = 1.0f - smoothstep(0.55f, 1.25f, dd);
                if (w <= 0) continue;
                u8* p = px + (zj * R + xi) * 4;
                p[0] = (u8)lerpf(p[0], 255, w); p[1] = (u8)lerpf(p[1], 255, w); p[2] = (u8)lerpf(p[2], 255, w);
                p[3] = (u8)maxf(p[3], 235 * w);
            }
    }
    tex_create(&gC.map_tex, R, R, px, GX_TF_RGBA8, false, true);
    gC.map_ok = true;
}

static const char* tag_name(int t) {
    static const char* n[] = {"-", "beach", "pier", "bay", "hill", "plaza", "lighthouse", "coast"};
    return t >= 0 && t < TAG_COUNT ? n[t] : "?";
}

// slalom stages swing alternate gates off the natural line so the racing line weaves
static void apply_slalom(float amp) {
    if (amp <= 0) return;
    int flip = 0;
    for (int i = 0; i < gC.npts; i++) {
        if (!s_isring[i] || s_kind[i] == RK_FINISH) continue;
        V3 a = gC.pt[(i + gC.npts - 1) % gC.npts], b = gC.pt[(i + 1) % gC.npts];
        V3 d = v3_norm(v3(b.x - a.x, 0, b.z - a.z));
        V3 side = v3(-d.z, 0, d.x);
        gC.pt[i] = v3_add(gC.pt[i], v3_scale(side, (flip++ & 1) ? amp : -amp));
    }
}

void gl_course_build(u32 seed, float ring_scale, float slalom) {
    memset(&gC, 0, sizeof gC);
    survey();
    layout(seed);
    subdivide();
    assign_rings();
    for (int i = 0; i < gC.npts; i++)
        if (s_isring[i]) s_rad[i] *= s_kind[i] == RK_FINISH ? clampf(ring_scale, 0.85f, 1.0f) : ring_scale;   // the tower stands right beside it
    apply_slalom(slalom);
    clearance();
    place_updrafts();
    place_stars(seed);
    place_crowd();
    build_map();

    const GlRing* fin = &gC.ring[gC.nrings - 1];
    V3 fwd = v3_norm(v3(fin->n.x, 0, fin->n.z));
    gC.start_pos = v3_add(fin->pos, v3_scale(fwd, 9.0f));
    gC.start_pos.y = maxf(fin->pos.y, gl_ground(gC.start_pos.x, gC.start_pos.z) + 5.0f);
    gC.start_yaw = atan2f(fwd.x, fwd.z);
    // kept far from a rounding edge: record times only compare when every seed races the same laps
    gC.laps = clampi((int)(1850.0f / maxf(gC.lap_len, 1.0f) + 0.5f), 2, 4);

    test_log("glide: island center (%.1f, %.1f) radius %.1f hmax %.1f ceiling %.1f dir %d", gC.center.x, gC.center.z,
             gC.island_r, gC.hmax, gC.ceiling, gC.dir);
    test_log("glide: course %d rings, %d control pts, %d line pts, lap %.0f units, %d laps, %d updrafts, %d stars, %d crowd",
             gC.nrings, gC.npts, gC.nline, gC.lap_len, gC.laps, gC.nup, gC.nstar, gC.ncrowd);
    // glide_traj=1 dumps the course for tools that plot racer trajectories
    int traj = test_get_int("glide_traj", 0);
    float min_clear = 1e9f;
    for (int i = 0; i < gC.nrings; i++) {
        const GlRing* k = &gC.ring[i];
        float clear = k->pos.y - k->radius - gl_ground(k->pos.x, k->pos.z);
        min_clear = minf(min_clear, clear);
        if (traj) test_log("rng %d %.1f %.1f %.1f %.3f %.3f %.3f %.1f", i, k->pos.x, k->pos.y, k->pos.z, k->n.x, k->n.y, k->n.z, k->radius);
        test_log("glide: ring %2d %-10s %s pos (%6.1f %5.1f %6.1f) ground %.1f bottom-clear %.1f", i, tag_name(k->tag),
                 k->kind == RK_BOOST ? "boost " : k->kind == RK_FINISH ? "finish" : "normal", k->pos.x, k->pos.y, k->pos.z,
                 gl_ground(k->pos.x, k->pos.z), clear);
    }
    for (int i = 0; i < gC.nup && traj; i++) test_log("upd %.1f %.1f %.1f %.1f", gC.up[i].base.x, gC.up[i].base.z, gC.up[i].radius, gC.up[i].top);
    for (int i = 0; i < gC.nline && traj; i += 4) test_log("lin %.1f %.1f %.1f", gC.line[i].x, gC.line[i].y, gC.line[i].z);
    float line_min = 1e9f, solid_min = WORLD_SOLID_REACH;
    for (int i = 0; i < gC.nline; i++) {
        V3 q = gC.line[i];
        line_min = minf(line_min, q.y - gl_ground(q.x, q.z));
        solid_min = minf(solid_min, world_solid_dist(q, NULL));
    }
    test_log("glide: min ring bottom clearance %.2f, min racing line clearance %.2f, %.2f to the nearest solid", min_clear, line_min, solid_min);
    test_expect(min_clear > 0.3f, "ring clips terrain (clearance %.2f)", min_clear);
    test_expect(line_min > 2.0f, "racing line too close to terrain (%.2f)", line_min);
    test_expect(solid_min > 2.6f, "racing line too close to something solid (%.2f)", solid_min);
    test_expect(gC.nrings >= 6, "course too short (%d rings)", gC.nrings);
}

void gl_course_free(void) {
    if (gC.map_ok) pi_free(gC.map_tex.data);
    gC.map_ok = false;
}
