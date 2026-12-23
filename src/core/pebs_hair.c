// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// peb hair: a shaped cap that follows a real hairline, with overlapping locks, curls, tails and
// curtains on it. everything follows one flow per style (a whorl, a parting or a tie), which also
// lays the strand texture. three fits per style: loose, pressed under a hat, pinched by a band
#include "pebs_internal.h"

#include "mem.h"

// ------------------------------------------------------------------ flow
// strands leave a parting line that ends in a whorl, or fan out of the whorl alone. psi names the
// strand, phi is how far along it a point lies (radians on the head)

typedef struct {
    V3 w, e1, e2;       // whorl (or the knot hair is drawn back to), and the front of the head seen from it
    V3 a, t, n;         // parting: its front end, the way back along it, its left
    float len;          // parting length, 0 = none
} Flow;

static V3 dir_of(float yaw, float pitch) { return v3(cosf(pitch) * sinf(yaw), sinf(pitch), cosf(pitch) * cosf(yaw)); }
static float dir_yaw(V3 d) { return atan2f(d.x, d.z); }
static float dir_pitch(V3 d) { return asinf(clampf(d.y, -1, 1)); }

static Flow flow_whorl(float yaw, float pitch) {
    Flow f = {.w = dir_of(yaw, pitch)};
    V3 fr = v3(0, -0.2f, 1);
    f.e1 = v3_norm(v3_sub(fr, v3_scale(f.w, v3_dot(fr, f.w))));
    f.e2 = v3_cross(f.w, f.e1);
    return f;
}

// a parting from the front hairline at (yaw, pitch) back to the whorl
static Flow flow_part(float yaw, float pitch, float wyaw, float wpitch) {
    Flow f = flow_whorl(wyaw, wpitch);
    f.a = dir_of(yaw, pitch);
    f.n = v3_norm(v3_cross(f.w, f.a));
    f.t = v3_cross(f.a, f.n);
    f.len = acosf(clampf(v3_dot(f.a, f.w), -1, 1));
    if (v3_dot(f.t, f.w) < 0) { f.t = v3_scale(f.t, -1); f.n = v3_scale(f.n, -1); }
    return f;
}

static void flow_at(const Flow* f, V3 d, float* psi, float* phi) {
    if (f->len > 0) {
        float al = atan2f(v3_dot(d, f->t), v3_dot(d, f->a)), be = asinf(clampf(v3_dot(d, f->n), -1, 1));
        if (al <= f->len && al > -1.2f) { *psi = al; *phi = fabsf(be); return; }
        // past the end of the parting the strands fan round the whorl
        V3 back = v3_sub(v3_scale(f->t, cosf(f->len)), v3_scale(f->a, sinf(f->len)));
        float x = fabsf(v3_dot(d, f->n)), y = v3_dot(d, back);
        *psi = f->len + atan2f(maxf(y, 0), x);
        *phi = acosf(clampf(v3_dot(d, f->w), -1, 1));
        return;
    }
    *psi = atan2f(v3_dot(d, f->e2), v3_dot(d, f->e1));
    *phi = acosf(clampf(v3_dot(d, f->w), -1, 1));
}

static V3 flow_dir(const Flow* f, float side, float psi, float phi) {
    float s = sinf(phi), c = cosf(phi);
    if (f->len > 0) {
        V3 n = v3_scale(f->n, side);
        if (psi <= f->len) return v3_add(v3_scale(v3_add(v3_scale(f->a, cosf(psi)), v3_scale(f->t, sinf(psi))), c), v3_scale(n, s));
        V3 back = v3_sub(v3_scale(f->t, cosf(f->len)), v3_scale(f->a, sinf(f->len)));
        float th = psi - f->len;
        return v3_add(v3_scale(f->w, c), v3_scale(v3_add(v3_scale(n, cosf(th)), v3_scale(back, sinf(th))), s));
    }
    return v3_add(v3_scale(f->w, c), v3_scale(v3_add(v3_scale(f->e1, cosf(psi)), v3_scale(f->e2, sinf(psi))), s));
}

// ------------------------------------------------------------------ styles

typedef struct { float yaw, pitch; } Knot;
// hairlines, front to nape: down the temple, a sideburn, over the ear, and the neck
static const Knot HL_SHORT[] = {{0, 0.66f}, {0.32f, 0.68f}, {0.62f, 0.69f}, {0.85f, 0.56f}, {1.03f, 0.30f}, {1.15f, 0.02f}, {1.24f, -0.17f}, {1.33f, -0.19f}, {1.40f, 0.00f},
                                {1.47f, 0.15f}, {1.60f, 0.17f}, {1.76f, 0.06f}, {1.92f, -0.18f}, {2.20f, -0.40f}, {2.60f, -0.52f}, {3.1416f, -0.55f}};
static const Knot HL_SOFT[] = {{0, 0.70f}, {0.40f, 0.70f}, {0.75f, 0.60f}, {1.00f, 0.36f}, {1.15f, 0.12f}, {1.25f, -0.04f}, {1.33f, -0.06f}, {1.40f, 0.05f},
                               {1.47f, 0.16f}, {1.60f, 0.17f}, {1.80f, 0.02f}, {2.00f, -0.20f}, {2.40f, -0.42f}, {3.1416f, -0.50f}};
static const Knot HL_FACE[] = {{0, 0.60f}, {0.35f, 0.58f}, {0.60f, 0.49f}, {0.78f, 0.32f}, {0.90f, 0.10f}, {0.97f, -0.08f}, {3.1416f, -0.08f}};
static const Knot HL_CLOUD[] = {{0, 0.60f}, {0.45f, 0.60f}, {0.72f, 0.50f}, {0.92f, 0.25f}, {1.04f, -0.08f}, {1.14f, -0.34f}, {1.60f, -0.44f}, {2.2f, -0.56f}, {3.1416f, -0.62f}};
static const Knot HL_FADE[] = {{0, 0.68f}, {0.55f, 0.70f}, {0.80f, 0.60f}, {1.00f, 0.34f}, {1.14f, 0.06f}, {1.24f, -0.10f}, {1.33f, -0.12f}, {1.40f, 0.03f},
                               {1.47f, 0.17f}, {1.62f, 0.18f}, {1.80f, 0.04f}, {2.05f, -0.20f}, {2.5f, -0.36f}, {3.1416f, -0.40f}};
static const Knot HL_RECEDE[] = {{0, 0.98f}, {0.25f, 1.04f}, {0.50f, 1.12f}, {0.72f, 0.98f}, {0.92f, 0.62f}, {1.08f, 0.28f}, {1.18f, 0.02f}, {1.26f, -0.12f}, {1.34f, -0.14f}, {1.40f, 0.02f},
                                 {1.47f, 0.15f}, {1.60f, 0.17f}, {1.76f, 0.06f}, {1.92f, -0.18f}, {2.20f, -0.40f}, {2.60f, -0.52f}, {3.1416f, -0.55f}};
static const Knot HL_BOWL[] = {{0, 0.30f}, {0.60f, 0.30f}, {0.95f, 0.24f}, {1.25f, 0.16f}, {1.47f, 0.13f}, {1.70f, 0.08f}, {2.10f, -0.10f}, {2.60f, -0.24f}, {3.1416f, -0.28f}};

typedef enum { TX_STRAND, TX_CURL } HairTex;
typedef struct {
    const Knot* line;
    u8 nline;
    float thick, top, back, edge;   // shell over the skull: general, extra over the crown, extra behind, at the hairline
    float lump, waves;              // soft clumps following the strands: height and how many around
    float shade, scale;             // base tone, texture repeats
    HairTex tex;
} Style;
#define HL(l) l, ARRAY_LEN(l)

static const Style ST[PEB_HAIRS] = {
    [1]  = {HL(HL_SHORT), 0.060f, 0.060f, 0.030f, 0.030f, 0.006f, 9, 0.86f, 1, TX_STRAND},      // short
    [2]  = {HL(HL_FACE), 0.085f, 0.050f, 0.040f, 0.045f, 0.010f, 7, 0.95f, 1, TX_STRAND},       // bob
    [3]  = {HL(HL_SOFT), 0.050f, 0.035f, 0.025f, 0.022f, 0.007f, 12, 0.95f, 1, TX_STRAND},      // ponytail
    [4]  = {HL(HL_SHORT), 0.070f, 0.075f, 0.030f, 0.032f, 0.006f, 8, 0.90f, 1, TX_STRAND},      // side part
    [5]  = {HL(HL_FACE), 0.075f, 0.050f, 0.040f, 0.045f, 0.009f, 8, 0.95f, 1, TX_STRAND},       // long
    [6]  = {HL(HL_SOFT), 0.050f, 0.030f, 0.020f, 0.022f, 0.007f, 12, 0.95f, 1, TX_STRAND},      // bun
    [7]  = {HL(HL_CLOUD), 0.150f, 0.120f, 0.060f, 0.080f, 0, 0, 0.96f, 1, TX_CURL},              // big curls
    [8]  = {HL(HL_SHORT), 0.050f, 0.030f, 0.020f, 0.028f, 0.004f, 9, 0.80f, 1, TX_STRAND},      // spiky
    [9]  = {HL(HL_FADE), 0.022f, 0.010f, 0.004f, 0.012f, 0, 0, 0.70f, 1, TX_STRAND},           // mohawk, the sides shorn
    [10] = {HL(HL_SHORT), 0.024f, 0.004f, 0.004f, 0.012f, 0, 0, 0.96f, 2.8f, TX_CURL},          // buzz
    [11] = {HL(HL_SHORT), 0.034f, 0.045f, 0.010f, 0.016f, 0.004f, 9, 0.90f, 0.7f, TX_STRAND},   // crew
    [12] = {HL(HL_SHORT), 0.065f, 0.105f, 0.050f, 0.034f, 0.006f, 9, 0.74f, 1, TX_STRAND},      // tousled
    [13] = {HL(HL_FACE), 0.085f, 0.055f, 0.045f, 0.050f, 0.012f, 7, 0.95f, 1, TX_STRAND},       // long waves
    [14] = {HL(HL_SOFT), 0.055f, 0.050f, 0.040f, 0.028f, 0.006f, 9, 0.84f, 1, TX_STRAND},       // pixie
    [15] = {HL(HL_CLOUD), 0.330f, 0.150f, 0.090f, 0.150f, 0, 0, 0.94f, 1.2f, TX_CURL},             // afro
    [16] = {HL(HL_SHORT), 0.050f, 0.060f, 0.030f, 0.024f, 0.008f, 12, 0.96f, 1, TX_STRAND},     // slicked back
    [17] = {HL(HL_RECEDE), 0.042f, 0.012f, 0.020f, 0.018f, 0.004f, 9, 0.92f, 1, TX_STRAND},     // receding
    [18] = {HL(HL_SHORT), 0.085f, 0.070f, 0.030f, 0.040f, 0, 0, 0.94f, 1.3f, TX_CURL},             // short curls
    [19] = {HL(HL_FACE), 0.080f, 0.050f, 0.040f, 0.045f, 0.009f, 8, 0.95f, 1, TX_STRAND},       // shoulder length
    [20] = {HL(HL_SOFT), 0.045f, 0.030f, 0.010f, 0.022f, 0.004f, 12, 0.78f, 1, TX_STRAND},      // locs
    [21] = {HL(HL_FADE), 0.024f, 0.0f, 0.004f, 0.012f, 0, 0, 0.94f, 1.3f, TX_CURL},             // high top
    [22] = {HL(HL_BOWL), 0.080f, 0.035f, 0.050f, 0.060f, 0.004f, 14, 0.96f, 1, TX_STRAND},      // bowl
    [23] = {HL(HL_SOFT), 0.050f, 0.030f, 0.020f, 0.022f, 0.007f, 10, 0.95f, 1, TX_STRAND},      // pigtails
};

static Flow style_flow(int st) {
    switch (st) {
        case 2: case 19: return flow_part(0.10f, 0.62f, 2.9f, 1.10f);
        case 5: case 13: return flow_part(-0.12f, 0.62f, -2.9f, 1.10f);
        case 23: return flow_part(0, 0.66f, PI_F, 0.90f);
        case 4: case 11: return flow_whorl(2.75f, 1.08f);
        case 3: return flow_whorl(PI_F, 0.46f);       // drawn back to the tie
        case 6: return flow_whorl(PI_F, 1.12f);       // drawn up to the knot
        case 16: return flow_whorl(PI_F, -0.63f);     // combed straight back, both ends just off the hair
        default: return flow_whorl(2.7f, 1.22f);
    }
}

// the way the locks on top are combed, where that is not how the scalp's own hair falls
static Flow comb_flow(int st) { return st == 4 ? flow_part(0.52f, 0.72f, 2.75f, 1.05f) : st == 11 ? flow_part(0.50f, 0.74f, 2.75f, 1.10f) : style_flow(st); }

float hairline(int style, float yaw) {
    const Style* s = &ST[style];
    if (!s->line) return 9;
    float a = fabsf(wrap_pi(yaw));
    for (int i = 1; i < s->nline; i++)
        if (a <= s->line[i].yaw) return lerpf(s->line[i - 1].pitch, s->line[i].pitch, smoothstep(0, 1, (a - s->line[i - 1].yaw) / (s->line[i].yaw - s->line[i - 1].yaw)) * 0.5f +
                                              0.5f * (a - s->line[i - 1].yaw) / (s->line[i].yaw - s->line[i - 1].yaw));
    return s->line[s->nline - 1].pitch;
}

// ------------------------------------------------------------------ fits

enum { FIT_LOOSE, FIT_HAT, FIT_BAND };

// the lowest and the highest line any crown hat's rim runs along, and a headband's line
static float rim_line(float yaw) { return 0.0375f + 0.265f * cosf(yaw) - 0.0725f * cosf(2 * yaw); }
static float rim_top(float yaw) { return 0.1975f + 0.155f * cosf(yaw); }
static float band_line(float yaw) { return 0.165f + 0.15f * cosf(yaw); }

// what is left of a hair's height at a point: pressed flat above a hat's rim, nipped in under a band
static float press(int fit, float yaw, float pitch, float h) {
    if (fit == FIT_LOOSE) return h;
    float flat = minf(h, HAIR_FLAT * 0.82f);
    if (fit == FIT_HAT) return lerpf(h, flat, smoothstep(rim_line(yaw) - 0.26f, rim_line(yaw) - 0.05f, pitch));
    float d = fabsf(pitch - band_line(yaw) - 0.06f);
    return lerpf(flat, h, smoothstep(0.06f, 0.26f, d));
}

// cap surface over the skull (0 = on the skin), 0 below the hairline
static float cap_height(int style, const Flow* f, float yaw, float pitch) {
    const Style* s = &ST[style];
    float h = hairline(style, yaw), k = (pitch - h) / (0.5f * PI_F - h);
    float body = s->edge + (s->thick - s->edge) * smoothstep(0.0f, 0.22f, k);
    body += s->top * smoothstep(0.35f, 1.35f, pitch) + s->back * smoothstep(0.1f, -0.9f, cosf(yaw)) * smoothstep(h, h + 0.5f, pitch) * smoothstep(1.5f, 0.6f, pitch);
    if (s->lump > 0) {
        float psi, phi;
        flow_at(f, dir_of(yaw, pitch), &psi, &phi);
        body += s->lump * (cosf(psi * s->waves + 1.7f * sinf(psi * 2.3f)) - 0.4f) * smoothstep(0.12f, 0.45f, phi) * smoothstep(0, 0.2f, k);
    }
    return body;
}

typedef struct { V3 c, r; int count; float size, height; } Cloud;
static const Cloud BIG = {{0, 0.014f, -0.014f}, {0.152f, 0.164f, 0.156f}, 30, 0.35f, 0.170f}, AFRO = {{0, 0.036f, -0.018f}, {0.174f, 0.170f, 0.172f}, 60, 0.26f, 0.070f},
                   TIGHT = {{0, 0.012f, -0.006f}, {0.135f, 0.164f, 0.146f}, 56, 0.27f, 0.085f};
static const Cloud* cloud_of(int style) { return style == 7 ? &BIG : style == 15 ? &AFRO : style == 18 ? &TIGHT : NULL; }
static float cloud_height(const Cloud* k, V3 q);
static float block_height(V3 q);

// the outside of a style, locks and all, as a fraction of the head's radius (1 = bare skin)
float hair_surface(int style, float yaw, float pitch) {
    if (style <= 0 || pitch < hairline(style, yaw)) return 1.0f;
    const Cloud* k = cloud_of(style);
    if (k) return 1.0f + cloud_height(k, skull(yaw, pitch, 1)) + k->height * 0.2f;
    if (style == 21 && pitch > 0.75f) return 1.0f + block_height(skull(yaw, pitch, 1));
    Flow f = style_flow(style);
    float extra = style == 12 || style == 14 ? 0.055f : style == 1 || style == 4 ? 0.032f : style == 8 ? 0.10f : 0.008f;
    return 1.0f + cap_height(style, &f, yaw, pitch) + extra;
}

// ------------------------------------------------------------------ build state

typedef struct { int style, fit, lod; const Style* s; Flow flow, comb; Rng rng; } HB;

static float h_at(const HB* b, float yaw, float pitch) { return press(b->fit, yaw, pitch, cap_height(b->style, &b->flow, yaw, pitch)); }

// where the strand texture lies at a direction. near is the strand its neighbours follow, so the
// coordinate never jumps a turn inside a face
static void strand_uv(const HB* b, V3 d, float near, float* u, float* v) {
    if (b->s->tex == TX_CURL) {
        // unrolled from the upper back of the head, as far from every hairline as it gets
        static const V3 C = {0, 0.8134f, -0.5817f};
        float y = d.y * C.y + d.z * C.z, z = d.z * C.y - d.y * C.z, th = acosf(clampf(y, -1, 1)), r = maxf(sinf(th), 1e-3f);
        *u = d.x / r * th * 1.7f * b->s->scale;
        *v = z / r * th * 1.7f * b->s->scale;
        return;
    }
    float psi, phi;
    flow_at(&b->flow, d, &psi, &phi);
    near = b->style == 16 ? PI_F : near * 0.999f;   // combed back: every strand runs up from the nape
    // from a parting the strands fall side by side, or they would all meet in a knot at the temple
    if (b->flow.len > 0) psi = 1.2f * (psi < b->flow.len ? lerpf(b->flow.len, psi, cosf(phi)) : psi);
    else psi += TAU_F * floorf((near - psi) / TAU_F + 0.5f);
    *u = psi * (5.0f / TAU_F);
    *v = phi * 0.45f * b->s->scale;
}

static int hv(const HB* b, V3 p, V3 d, float near, float shade) {
    float u, v;
    strand_uv(b, d, near, &u, &v);
    return pb_uv(p, grey(shade * b->s->shade), u, v);
}

// ------------------------------------------------------------------ cap

static const float COL_HERO[] = {0, 0.12f, 0.25f, 0.38f, 0.51f, 0.64f, 0.76f, 0.87f, 0.97f, 1.06f, 1.14f, 1.21f, 1.28f, 1.35f, 1.41f, 1.48f, 1.57f, 1.68f, 1.80f, 1.92f, 2.06f, 2.22f, 2.40f, 2.58f, 2.77f, 2.96f, 3.1416f};
static const float COL_FULL[] = {0, 0.26f, 0.52f, 0.76f, 0.96f, 1.12f, 1.24f, 1.34f, 1.42f, 1.54f, 1.74f, 1.94f, 2.24f, 2.55f, 2.86f, 3.1416f};
static const float COL_MED[] = {0, 0.55f, 0.90f, 1.18f, 1.34f, 1.49f, 2.00f, 2.58f, 3.1416f};
static const float COL_FAR[] = {0, 0.7854f, 1.5708f, 2.3562f, 3.1416f};   // the far head's own columns, so nothing pokes through
static const float* const COLS[PL_COUNT] = {COL_HERO, COL_FULL, COL_MED, COL_FAR};
static const int NCOL[PL_COUNT] = {ARRAY_LEN(COL_HERO), ARRAY_LEN(COL_FULL), ARRAY_LEN(COL_MED), ARRAY_LEN(COL_FAR)};
// how deep the edge tucks in: past the sunken scalp and the middle of a facet, or daylight shows at the temples
static const float TUCK[PL_COUNT] = {-0.035f, -0.060f, -0.125f, -0.150f};
static const int CAP_ROWS[PL_COUNT] = {13, 7, 4, 2}, UNDER_ROWS[PL_COUNT] = {7, 4, 3, 2};   // UNDER: mostly hidden by locks

// a crown hat hides everything above its rim, so hair under one stops a little way in
static float cap_top(int fit, int lod, float yaw, float h0) { return fit == FIT_HAT ? maxf(h0, rim_top(yaw) + (lod < PL_MED ? 0.14f : lod == PL_MED ? 0.08f : 0.0f)) : 0.5f * PI_F; }

// every column runs from a lip tucked under the hairline up to the crown. returns the first row's
// index, from which hanging hair carries on
static int cap(const HB* b, float open) {
    bool locks = b->style == 1 || b->style == 12 || b->style == 14;
    int half = NCOL[b->lod], n = 2 * half - 1, nv = locks ? UNDER_ROWS[b->lod] : CAP_ROWS[b->lod], base = pb_count();
    // coarse levels need more height at the edge to clear the head's own facets
    static const float LOW[PL_COUNT] = {0.008f, 0.024f, 0.048f, 0.060f};
    // over a bare crown the far rows sit on the head's own
    bool thin = b->lod == PL_FAR && hair_bares_crown(b->style);
    static const float THIN[4] = {-1, 0.30f, 0.95f, 0.5f * PI_F};
    if (thin) nv = 3;
    float row[2][64];
    for (int j = -1; j <= nv; j++) {
        float *at = row[(j + 1) & 1], *below = row[j & 1];
        for (int i = 0; i < n; i++) {
            float yaw = i < half ? -COLS[b->lod][half - 1 - i] : COLS[b->lod][i - half + 1];
            float h0 = hairline(b->style, yaw), t = maxf(j, 0) / (float)nv;
            // too coarse to follow a sideburn and the ear: go between the two
            if (b->lod == PL_FAR && fabsf(fabsf(yaw) - 1.57f) < 0.1f) h0 = 0.5f * (h0 + hairline(b->style, 1.28f));
            // and the fringe is part of the cap
            if (b->lod == PL_FAR && (b->style == 12 || b->style == 14)) h0 -= 0.24f * smoothstep(0.5f, 0.9f, cosf(yaw));
            float pitch = thin && j > 0 ? maxf(THIN[j], h0) : lerpf(h0, cap_top(b->fit, b->lod, yaw, h0), powf(t, 1.12f));
            float h = maxf(h_at(b, yaw, pitch), thin ? 0.09f : LOW[b->lod]);
            if (j < 0) { pitch -= 0.035f; h = TUCK[b->lod]; }
            // the edge lies in its own shade
            float sh = fabsf(yaw) > open ? 1.0f : j < 0 ? 0.70f : 0.84f + 0.16f * smoothstep(0, 0.35f, t);
            hv(b, skull(yaw, pitch, 1 + h), dir_of(yaw, pitch), yaw, sh);
            at[i] = pitch;
        }
        for (int i = 0; j >= 0 && i + 1 < n; i++) {
            float yaw = i < half ? -COLS[b->lod][half - 1 - i] : COLS[b->lod][i - half + 1];
            float yaw1 = i + 1 < half ? -COLS[b->lod][half - 2 - i] : COLS[b->lod][i - half + 2];
            if (j == 0 && minf(fabsf(yaw), fabsf(yaw1)) > open - 0.01f) continue;
            if (b->fit == FIT_HAT && minf(hairline(b->style, yaw), hairline(b->style, yaw1)) > rim_top(yaw) + 0.13f) continue;
            // folded along the short way across, or a slanted cell cuts through the head
            int p = base + j * n + i, q = p + n;
            if (fabsf(at[i + 1] - below[i]) > fabsf(at[i] - below[i + 1])) pb_quad(p + 1, q + 1, q, p);
            else pb_quad(p, p + 1, q + 1, q);
        }
    }
    for (int j = 0; j <= nv + 1; j++) pb_weld(base + j * n, base + j * n + n - 1);
    for (int i = 1; i < n && b->fit != FIT_HAT; i++) pb_weld(base + (nv + 1) * n, base + (nv + 1) * n + i);
    return base + n;
}

// ------------------------------------------------------------------ locks
// a lock is an arch laid along a strand: its edges tuck into the cap, so neighbours meet in clean
// creases, and its tip tapers. past the hairline it hangs free and gets an underside

typedef struct {
    float side, psi, a, b;      // strand, and where along it the lock starts and ends (radians from the whorl)
    float w, lift;              // half width in peb units, height over the cap as a fraction of the head
    float sway, drift;          // wave across the strand, steady turn toward the tip
    float tip;                  // extra lift at the tip
    float root;                 // width at the start, as a fraction of w
} Lock;

static float line_phi(const HB* b, float side, float psi) {
    float lo = 0.1f, step = 0.06f;
    for (; lo < 3.0f; lo += step) {
        V3 d = flow_dir(&b->comb, side, psi, lo);
        if (dir_pitch(d) < hairline(b->style, dir_yaw(d))) break;
    }
    return lo;
}

// how deep a lock's root sits: under the flat facets of the cap round the whorl
static const float ROOT[PL_COUNT] = {0.018f, 0.040f, 0.070f, 0.070f};

static void lock(HB* b, const Lock* L) {
    int nl = b->lod == PL_HERO ? 6 : b->lod == PL_FULL ? 4 : 2, nw = b->lod == PL_HERO ? 5 : 3;
    int base = pb_count();
    float tone = 0.94f + 0.12f * rng_f(&b->rng);
    float uo = rng_f(&b->rng);
    // behind the ears loose ends lie on the head, or they hang in the air beside the jaw
    float nape = smoothstep(1.50f, 1.62f, fabsf(dir_yaw(flow_dir(&b->comb, L->side, L->psi + L->drift, L->b))));
    float free_t = 2, sink = b->lod == PL_HERO ? 0.016f : b->lod == PL_FULL ? 0.024f : 0.038f;   // under the cap's flat facets
    for (int j = 0; j <= nl; j++) {
        float t = (float)j / nl, phi = lerpf(L->a, L->b, t);
        float psi = L->psi + (L->sway * sinf(t * 4.4f + 0.6f) + L->drift * t * t) / maxf(sinf(phi), 0.35f);
        V3 d = flow_dir(&b->comb, L->side, psi, phi), d1 = flow_dir(&b->comb, L->side, psi, phi + 0.02f);
        float yaw = dir_yaw(d), pitch = dir_pitch(d);
        bool bare = pitch < hairline(b->style, yaw);
        if (bare && free_t > 1) free_t = t;
        float root = ROOT[b->lod] * (1 - smoothstep(0, 0.22f, t));
        float grow = smoothstep(0, 0.30f, t) * (1 - 0.35f * smoothstep(0.6f, 1.0f, t)), w = L->w * lerpf(L->root, 1, smoothstep(0, 0.35f, t)) * (1 - 0.86f * powf(t, 2.8f));
        V3 across = v3_norm(v3_cross(v3_sub(d1, d), d));
        for (int k = 0; k < nw; k++) {
            float x = (float)k / (nw - 1) * 2 - 1, arch = 1 - x * x;
            V3 dk = v3_norm(v3_add(d, v3_scale(across, x * w / HX)));
            float y2 = dir_yaw(dk), p2 = dir_pitch(dk);
            float cover = b->s->edge;
            if (p2 >= hairline(b->style, y2)) cover = cap_height(b->style, &b->flow, y2, p2);
            float h = cover + L->lift * grow * (bare ? 0.55f + 0.45f * arch : arch) + L->tip * t * t - (bare ? 0 : maxf(sink * (1 - arch), root));
            h = press(b->fit, y2, p2, h);
            float on = nape * smoothstep(-0.04f, 0.08f, hairline(b->style, y2) - p2);
            V3 p = skull(y2, p2, 1 + lerpf(h, 0.022f * arch - 0.6f * sink, on));
            float sh = tone * (0.66f + 0.34f * arch) * (0.80f + 0.20f * smoothstep(0, 0.4f, t));
            pb_uv(p, grey(sh), uo + x * w * 9.0f, t * (L->b - L->a) * 0.45f + uo);
        }
    }
    for (int j = 0; j < nl; j++) pb_rows(base + j * nw, base + (j + 1) * nw, nw, false);
    if (free_t < 1 && b->lod < PL_MED) {
        int j0 = clampi((int)(free_t * nl), 0, nl - 1), u = pb_count();
        for (int j = j0; j <= nl; j++)
            for (int k = 0; k < nw; k += nw - 1) pb_copy(base + j * nw + k, 0.55f);
        for (int j = 0; j < nl - j0; j++) pb_quad(u + j * 2 + 1, u + j * 2, u + j * 2 + 2, u + j * 2 + 3);
    }
}

// a course of locks right round the head, like slates: from and to are fractions of the way from
// the whorl to the hairline
typedef struct { float from, to; int n; float w, lift, sway, jitter, tip; } Course;

static void course(HB* b, const Course* c, float skip_front) {
    int n = b->lod == PL_MED ? (c->n + 1) / 2 : c->n;
    float w = c->w * c->n / n;
    for (int i = 0; i < n; i++) {
        float psi = ((i + 0.5f) / n * 2 - 1) * PI_F + c->jitter * (rng_f(&b->rng) - 0.5f) * TAU_F / n;
        float r1 = rng_f(&b->rng), r2 = rng_f(&b->rng), r3 = rng_f(&b->rng);
        if (fabsf(psi) < skip_front) continue;
        float end = line_phi(b, 1, psi);
        Lock L = {1, psi, end * c->from, end * (c->to + c->jitter * 0.16f * (r1 - 0.5f)), w * (0.85f + 0.3f * r2), c->lift * (0.85f + 0.3f * r3),
                  c->sway * (r1 < 0.5f ? 1 : -1), c->sway * 1.5f * (r2 - 0.5f), c->tip, 0.55f};
        lock(b, &L);
    }
}

// ------------------------------------------------------------------ curls
// one bumpy surface over a rounded cloud: every curl is a dome, the creases between fall into shade

// how far out along a skull direction the cloud reaches, as a fraction of the head
static float cloud_height(const Cloud* k, V3 q) {
    V3 a = v3(q.x / k->r.x, q.y / k->r.y, q.z / k->r.z), o = v3(k->c.x / k->r.x, k->c.y / k->r.y, k->c.z / k->r.z);
    float aa = v3_dot(a, a), ao = v3_dot(a, o), oo = v3_dot(o, o);
    return (ao + sqrtf(maxf(ao * ao - aa * (oo - 1), 0))) / aa - 1;
}

static void curl_cloud(HB* b, const Cloud* k) {
    static const int NU[PL_COUNT] = {52, 28, 14, 9}, NV[PL_COUNT] = {24, 12, 6, 3};
    int half = NCOL[b->lod], n, nv = NV[b->lod], base = pb_count();
    bool even = b->style != 18;   // short curls need the hairline's own columns round the ear
    n = even ? NU[b->lod] + 1 : 2 * half - 1;
    // the curls' middles, spread evenly over the head, and one over their radius squared
    V3 mid[64];
    float inv[64];
    for (int m = 0; m < k->count; m++) {
        float r = k->size * (0.88f + 0.24f * (sinf(m * 5.1f) * 0.5f + 0.5f));
        mid[m] = dir_of(m * 2.39996f, asinf(lerpf(-0.80f, 0.995f, (m + 0.5f) / k->count)));
        inv[m] = 2 / (r * r);
    }
    for (int j = 0; j <= nv; j++)
        for (int i = 0; i < n; i++) {
            float yaw = even ? ((float)i / (n - 1) * 2 - 1) * PI_F : i < half ? -COLS[b->lod][half - 1 - i] : COLS[b->lod][i - half + 1];
            float h0 = hairline(b->style, yaw), t = (float)j / nv, pitch = lerpf(h0 - 0.05f, cap_top(b->fit, b->lod, yaw, h0), powf(t, 0.92f));
            V3 d = dir_of(yaw, pitch);
            float near = 1;
            for (int m = 0; m < k->count; m++) near = minf(near, (1 - v3_dot(d, mid[m])) * inv[m]);
            float best = sqrtf(1 - near);
            // the rim rounds over like the edge of a cushion
            float e = minf(t / lerpf(0.20f, 0.34f, smoothstep(0.2f, 0.9f, cosf(yaw))), 1), round = sqrtf(1 - (1 - e) * (1 - e));
            float h = lerpf(-0.03f, cloud_height(k, skull(yaw, pitch, 1)), round) + k->height * (best - 0.45f) * round;
            h = j ? maxf(press(b->fit, yaw, pitch, h), 0.02f) : TUCK[b->lod];
            hv(b, skull(yaw, pitch, 1 + h), d, yaw, (0.62f + 0.42f * best) * (0.74f + 0.26f * round));
        }
    for (int j = 0; j < nv; j++) pb_rows(base + j * n, base + (j + 1) * n, n, false);
    for (int j = 0; j <= nv; j++) pb_weld(base + j * n, base + j * n + n - 1);
    for (int i = 1; i < n && b->fit != FIT_HAT; i++) pb_weld(base + nv * n, base + nv * n + i);
}

// ------------------------------------------------------------------ hanging hair

// the column beside the face where hanging hair starts
static const float OPEN[PL_COUNT] = {0.97f, 0.96f, 0.90f, 0.785f};

typedef struct { float len, wave, curl, spread; } Hang;   // curl turns the ends in (+) or out (-)

// a vertex of the hanging sheet, t down from the cap's lower edge. it falls clear of the
// shoulders and ends in soft points; in < 1 moves it toward the neck
static int hang_v(const HB* b, const Hang* k, float yaw, float t, float in, float shade) {
    float side = smoothstep(2.1f, 1.1f, fabsf(yaw));            // 1 beside the face, 0 behind
    float clump = cosf(yaw * 5.5f + 0.8f * sinf(yaw * 3.1f));
    float p0 = hairline(b->style, yaw);
    V3 top = skull(yaw, p0, 1 + maxf(h_at(b, yaw, p0), 0.02f));
    float bottom = -k->len * (1 - 0.20f * side) * (1 - 0.035f * clump * clump), y = lerpf(top.y, minf(bottom, top.y - 0.02f), t);
    float r = 1 + k->spread * smoothstep(0, 1, t) - k->curl * smoothstep(0.5f, 1.0f, t) + b->s->lump * clump * minf(t * 2, 1) +
              k->wave * sinf(t * 7.0f + yaw * 1.7f) * smoothstep(0.05f, 0.4f, t);
    // below the jaw it has to hang behind the shoulders
    float zb = smoothstep(-0.125f, -0.195f, y) * side;
    V3 p = v3(top.x * r * (1 - 0.30f * zb), y, top.z * r - 0.060f * zb - 0.006f * t);
    if (in < 1) { p.x *= in; p.z = p.z * in + 0.002f; }
    float u, v;
    strand_uv(b, dir_of(yaw, p0), yaw, &u, &v);
    return pb_uv(p, grey(shade * (1 - 0.14f * t) * (1 + 0.06f * clump) * b->s->shade), u, v + (top.y - y) / HX * 0.45f);
}

// long hair carries on from the cap's lower row, round the back from one side of the face to the other
static void curtain(HB* b, int row, Hang k) {
    int half = NCOL[b->lod], n = 2 * half - 1, k0 = 0, nv = b->lod == PL_HERO ? 12 : b->lod == PL_FULL ? 5 : b->lod == PL_MED ? 3 : 2;
    while (COLS[b->lod][k0] < OPEN[b->lod] - 0.01f) k0++;
    int col[64], nc = 0;
    for (int i = half - 1 + k0; i < n; i++) col[nc++] = i;
    for (int i = 1; i <= half - 1 - k0; i++) col[nc++] = i;
    #define YAW(c) (col[c] < half ? -COLS[b->lod][half - 1 - col[c]] : COLS[b->lod][col[c] - half + 1])
    int prev = 0;
    for (int j = 1; j <= nv; j++) {
        int first = pb_count();
        for (int c = 0; c < nc; c++) hang_v(b, &k, YAW(c), (float)j / nv, 1, 1);
        for (int c = 0; c + 1 < nc; c++) {
            int a0 = j == 1 ? row + col[c] : prev + c, a1 = j == 1 ? row + col[c + 1] : prev + c + 1;
            pb_quad(a0, first + c, first + c + 1, a1);
        }
        prev = first;
    }
    // the inside, then the thickness along the bottom and beside the face
    // it bends with the outside: a flat inside would leave the far side an outline round thin air
    int in = pb_count(), last = in + nv * nc;
    for (int j = 0; j <= nv; j++)
        for (int c = 0; c < nc; c++) hang_v(b, &k, YAW(c), (float)j / nv, 0.92f, 0.48f);
    for (int j = 0; j < nv; j++) pb_rows(in + j * nc, in + (j + 1) * nc, nc, false);
    // a far head's facets fall short of the hair beside it, so there the edge reaches in behind them
    bool far = b->lod == PL_FAR;
    for (int c = 0; c + 1 < nc && !far; c++) pb_quad(prev + c, last + c, last + c + 1, prev + c + 1);
    for (int e = 0; e < 2; e++) {
        int s = pb_count();
        for (int j = 0; j <= nv; j++)
            for (int q = 0; q < 2; q++) hang_v(b, &k, YAW(e ? nc - 1 : 0), (float)j / nv, !q ? 1 : far ? 0.72f : 0.92f, q ? 0.6f : 0.95f);
        for (int j = 0; j < nv; j++) {
            int g = s + j * 2;
            if (e) pb_quad(g, g + 2, g + 3, g + 1);
            else pb_quad(g, g + 1, g + 3, g + 2);
        }
    }
    #undef YAW
}

// a gathered tail along a curve: fluted like a bundle of strands
static void tail(HB* b, const V3* p, const float* r, int n, int seg, float flute) {
    int base = pb_count();
    for (int j = 0; j < n; j++) {
        V3 t = v3_norm(v3_sub(p[j < n - 1 ? j + 1 : j], p[j > 0 ? j - 1 : j]));
        V3 bx = v3_norm(v3_cross(fabsf(t.x) > 0.9f ? v3(0, 1, 0) : v3(1, 0, 0), t)), by = v3_cross(t, bx);
        for (int i = 0; i <= seg; i++) {
            float a = TAU_F * i / seg, k = 1 + flute * cosf(a * 3 + 0.9f * sinf(j * 0.8f));
            pb_uv(v3_add(p[j], v3_add(v3_scale(bx, cosf(a) * r[j] * k), v3_scale(by, sinf(a) * r[j] * k))),
                  grey(b->s->shade * (j == 0 ? 0.7f : 1.0f - 0.10f * j / n) * (0.90f + 0.10f * k / (1 + flute))), (float)i / seg, j * 0.22f);
        }
    }
    int c = pb_uv(v3_add(p[n - 1], v3_scale(v3_norm(v3_sub(p[n - 1], p[n - 2])), r[n - 1] * 1.6f)), grey(b->s->shade * 0.85f), 0.5f, n * 0.22f);
    for (int j = 0; j + 1 < n; j++) pb_rows(base + j * (seg + 1), base + (j + 1) * (seg + 1), seg + 1, false);
    for (int i = 0; i < seg; i++) pb_tri(base + (n - 1) * (seg + 1) + i, base + (n - 1) * (seg + 1) + i + 1, c);
    for (int j = 0; j < n; j++) pb_weld(base + j * (seg + 1), base + j * (seg + 1) + seg);
}

static Mesh* tie_ring(V3 c, V3 axis, float r, int lod) {
    if (lod == PL_FAR) return NULL;
    mb_begin(0);
    Mtx m;
    mtx_align_y(m, c, v3_add(c, axis), 1);
    mb_torus(m, r, 0.0075f, lod == PL_HERO ? 14 : lod == PL_FULL ? 9 : 6, lod == PL_HERO ? 8 : 5, rgb(62, 64, 76));
    return mb_end(0);
}

static const int TAIL_SEG[PL_COUNT] = {12, 7, 5, 4};

// tails swing on their own mesh; hats push the tie down below their rim
static void dangles(HB* b, PartMesh* pm) {
    bool low = b->fit == FIT_HAT;
    int st = b->style, seg = TAIL_SEG[b->lod], n = b->lod == PL_HERO ? 10 : b->lod == PL_FULL ? 6 : 4;
    V3 p[11];
    float r[11];
    if (st == 3) {
        V3 k = skull(PI_F, low ? -0.36f : 0.44f, 1.035f);
        pb_begin(NULL);
        for (int i = 0; i < n; i++) {
            float t = (float)i / (n - 1);
            p[i] = v3(0.006f * sinf(t * 4), k.y + (low ? 0 : 0.020f * sinf(t * 2.6f)) - 0.185f * t * t - 0.012f * t, k.z - 0.008f - 0.048f * sinf(t * 2.1f) + 0.012f * t * t);
            r[i] = (0.017f + 0.019f * sinf(minf(t * 3.0f, 1.2f))) * (1 - 0.72f * powf(t, 2.6f));
        }
        tail(b, p, r, n, seg, 0.10f);
        pm->dangle = pb_end();
        pm->fixed = tie_ring(v3(k.x, k.y, k.z - 0.006f), v3_norm(v3_sub(p[1], p[0])), 0.0185f, b->lod);
        pm->pivot = k;
        pm->swing = 1.0f;
    } else {
        pb_begin(NULL);
        Mesh* ties = NULL;
        for (int sd = -1; sd <= 1; sd += 2) {
            V3 k = skull(sd * 1.92f, low ? -0.22f : 0.12f, 1.05f);
            // gathered from inside the hair, or the tie is a hoop with sky in it
            p[0] = v3(k.x - sd * 0.016f, k.y, k.z - 0.004f);
            r[0] = 0.0135f;
            for (int i = 0; i < n; i++) {
                float t = (float)i / (n - 1);
                p[i + 1] = v3(k.x + sd * (0.012f + 0.030f * sinf(t * 2.2f)), k.y - 0.150f * t * (0.35f + 0.65f * t) + 0.010f * sinf(t * 3), k.z - 0.004f - 0.010f * t);
                r[i + 1] = (0.014f + 0.013f * sinf(minf(t * 3.2f, 1.25f))) * (1 - 0.70f * powf(t, 2.4f));
            }
            tail(b, p, r, n + 1, seg, 0.10f);
        }
        pm->dangle = pb_end();
        if (b->lod < PL_FAR) {
            mb_begin(0);
            for (int sd = -1; sd <= 1; sd += 2) {
                V3 k = skull(sd * 1.92f, low ? -0.22f : 0.12f, 1.05f);
                Mtx m;
                V3 c = v3(k.x + sd * 0.010f, k.y, k.z - 0.004f);
                mtx_align_y(m, c, v3_add(c, v3_norm(v3(sd, -0.3f, -0.1f))), 1);
                mb_torus(m, 0.0150f, 0.0062f, b->lod == PL_HERO ? 14 : 8, b->lod == PL_HERO ? 8 : 5, rgb(62, 64, 76));
            }
            ties = mb_end(0);
        }
        pm->fixed = ties;
        pm->pivot = v3(0, skull(1.92f, low ? -0.22f : 0.12f, 1).y, -0.03f);
        pm->swing = 0.55f;
    }
    pm->dangle_tinted = true;
}

// ------------------------------------------------------------------ the styles' own pieces

static void bun(HB* b) {
    // coiled strands: the flutes wind round the knot
    int nu = b->lod == PL_HERO ? 26 : b->lod == PL_FULL ? 12 : b->lod == PL_MED ? 7 : 5, nv = b->lod == PL_HERO ? 14 : b->lod == PL_FULL ? 7 : 4;
    V3 k = skull(PI_F, 1.12f, b->lod == PL_FAR ? 0.96f : 1.06f), ax = v3_norm(v3_add(dir_of(PI_F, 1.12f), v3(0, 0.25f, 0)));
    V3 c = v3_add(k, v3_scale(ax, 0.030f)), bx = v3(1, 0, 0), bz = v3_cross(bx, ax);
    int base = pb_count();
    for (int j = 0; j <= nv; j++)
        for (int i = 0; i <= nu; i++) {
            float th = PI_F * j / nv, a = TAU_F * i / nu, coil = cosf(a * 3 + th * 3.2f);
            float r = 0.046f * (1 + 0.055f * coil * sinf(th));
            V3 p = v3_add(c, v3_add(v3_scale(ax, -cosf(th) * r * 0.86f), v3_add(v3_scale(bx, sinf(th) * sinf(a) * r), v3_scale(bz, sinf(th) * cosf(a) * r))));
            pb_uv(p, grey(b->s->shade * (0.94f + 0.06f * coil) * (0.80f + 0.20f * smoothstep(0.15f, 0.6f, th / PI_F))), (float)i / nu * 2 + th * 0.55f, th * 0.5f);
        }
    for (int j = 0; j < nv; j++) pb_rows(base + j * (nu + 1), base + (j + 1) * (nu + 1), nu + 1, false);
    for (int j = 0; j <= nv; j++) pb_weld(base + j * (nu + 1), base + j * (nu + 1) + nu);
}

// a tapering tuft of hair standing off the head, bent toward the way it is combed
static void tuft(HB* b, float yaw, float pitch, V3 lean, float len, float w) {
    int seg = b->lod == PL_HERO ? 8 : b->lod == PL_FULL ? 5 : 3, nn = b->lod == PL_HERO ? 5 : b->lod == PL_FULL ? 3 : 2, base = pb_count();
    float h = press(b->fit, yaw, pitch, cap_height(b->style, &b->flow, yaw, pitch));
    V3 root = skull(yaw, pitch, 1 + h - 0.05f), up = v3_norm(v3(root.x / HX, root.y / HY, root.z / HZ));
    V3 bx = v3_norm(v3_cross(up, lean)), bz = v3_cross(bx, up);
    float uo = rng_f(&b->rng), tone = 0.95f + 0.1f * rng_f(&b->rng);
    for (int j = 0; j < nn; j++) {
        float t = (float)j / nn, r = w * (1 - powf(t, 1.5f) * 0.92f);
        V3 c = v3_add(root, v3_scale(v3_add(v3_scale(up, t * (1 - 0.35f * t)), v3_scale(lean, 0.95f * t * t)), len));
        for (int i = 0; i <= seg; i++) {
            float a = TAU_F * i / seg;
            pb_uv(v3_add(c, v3_add(v3_scale(bx, cosf(a) * r), v3_scale(bz, sinf(a) * r * 0.8f))), grey(tone * lerpf(0.62f, 1.0f, smoothstep(0, 0.6f, t))), uo + (float)i / seg * 0.5f, t * 0.4f);
        }
    }
    int tip = pb_uv(v3_add(root, v3_scale(v3_add(v3_scale(up, 0.65f), v3_scale(lean, 0.95f)), len)), grey(tone), uo + 0.25f, 0.4f);
    for (int j = 0; j + 1 < nn; j++) pb_rows(base + (j + 1) * (seg + 1), base + j * (seg + 1), seg + 1, false);
    for (int i = 0; i < seg; i++) pb_tri(base + (nn - 1) * (seg + 1) + i + 1, base + (nn - 1) * (seg + 1) + i, tip);
    for (int j = 0; j < nn; j++) pb_weld(base + j * (seg + 1), base + j * (seg + 1) + seg);
}

static void spikes(HB* b) {
    // {yaw, pitch, length, width}: a tall front row, a crown, and shorter tufts round the back
    static const float S[17][4] = {{0.0f, 0.84f, 0.078f, 0.029f}, {0.42f, 0.86f, 0.074f, 0.028f}, {-0.42f, 0.86f, 0.074f, 0.028f}, {0.86f, 0.80f, 0.060f, 0.026f}, {-0.86f, 0.80f, 0.060f, 0.026f},
                                    {0.30f, 1.18f, 0.076f, 0.029f}, {-0.30f, 1.18f, 0.076f, 0.029f}, {1.30f, 1.08f, 0.064f, 0.028f}, {-1.30f, 1.08f, 0.064f, 0.028f}, {0.0f, 1.52f, 0.072f, 0.029f},
                                    {2.35f, 1.12f, 0.062f, 0.028f}, {-2.35f, 1.12f, 0.062f, 0.028f}, {3.14f, 1.02f, 0.060f, 0.028f}, {1.70f, 0.70f, 0.046f, 0.025f}, {-1.70f, 0.70f, 0.046f, 0.025f},
                                    {2.65f, 0.60f, 0.048f, 0.026f}, {-2.65f, 0.60f, 0.048f, 0.026f}};
    for (int i = 0; i < 17; i++) {
        V3 lean = v3_norm(v3(0.30f * sinf(S[i][0]) + 0.12f, 0.70f, cosf(S[i][0]) > 0.3f ? -0.15f : -0.75f));
        tuft(b, S[i][0], S[i][1], lean, S[i][2] * 0.74f * (1 + 0.12f * sinf(i * 2.3f)), S[i][3] * 1.08f);
    }
}

static void crest(HB* b) {
    // a mohawk: one fin along the middle with a notched edge, raked back
    int nu = b->lod == PL_HERO ? 48 : b->lod == PL_FULL ? 24 : b->lod == PL_MED ? 13 : 7, nh = b->lod == PL_HERO ? 5 : b->lod == PL_FULL ? 3 : 2;
    for (int sd = -1; sd <= 1; sd += 2) {
        int base = pb_count();
        for (int j = 0; j <= nh; j++)
            for (int i = 0; i <= nu; i++) {
                float t = (float)i / nu, h = (float)j / nh, a = lerpf(0.80f, 2.80f, t);
                float notch = b->lod <= PL_FULL ? fabsf(fmodf(t * 11.0f, 1.0f) - 0.5f) * 2 : 0.4f;
                float len = (0.062f + 0.026f * sinf(t * 2.9f + 0.2f)) * smoothstep(0, 0.07f, t) * smoothstep(1.0f, 0.90f, t) * (1 - 0.17f * notch * h);
                // both sides meet along the top and at the ends
                float aa = a + 0.22f * h * h, wide = 0.0200f * powf(1 - h * h, 0.7f) * smoothstep(0, 0.06f, t) * smoothstep(1.0f, 0.92f, t);
                V3 d = v3(0, sinf(aa), cosf(aa));
                float r = (b->lod == PL_FAR ? 0.80f : 0.985f) + len * h / HY;
                pb_uv(v3(sd * wide, d.y * HY * r, d.z * HZ * r * (d.z < 0 ? 1.03f : 1)), grey((0.60f + 0.48f * powf(h, 0.7f)) * (1 - 0.10f * notch * h)), t * 2.4f, h * 0.5f);
            }
        for (int j = 0; j < nh; j++) {
            if (sd < 0) pb_rows(base + (j + 1) * (nu + 1), base + j * (nu + 1), nu + 1, false);
            else pb_rows(base + j * (nu + 1), base + (j + 1) * (nu + 1), nu + 1, false);
        }
    }
}

// a flat-topped block that grows out of the fade: the head's radius stretched to a soft box
static float block_height(V3 q) {
    float x = fabsf(q.x) / 0.106f, y = fabsf(q.y) / 0.212f, z = fabsf(q.z + 0.004f) / 0.112f;
    return 1.0f / powf(powf(x, 9) + powf(y, 9) + powf(z, 9), 1.0f / 9) - 1;
}

static void high_top(HB* b) {
    int half = NCOL[b->lod], n = 2 * half - 1, nv = b->lod == PL_HERO ? 14 : b->lod == PL_FULL ? 8 : b->lod == PL_MED ? 5 : 3, base = pb_count();
    for (int j = 0; j <= nv; j++)
        for (int i = 0; i < n; i++) {
            float yaw = i < half ? -COLS[b->lod][half - 1 - i] : COLS[b->lod][i - half + 1];
            float h0 = lerpf(0.46f, 0.70f, smoothstep(-0.3f, 0.8f, cosf(yaw))), t = (float)j / nv, pitch = lerpf(h0, 0.5f * PI_F, powf(t, 0.9f));
            V3 d = dir_of(yaw, pitch);
            float h = lerpf(ST[21].thick, maxf(block_height(skull(yaw, pitch, 1)), ST[21].thick), smoothstep(0.0f, 0.12f, t));
            h = press(b->fit, yaw, pitch, h);
            hv(b, skull(yaw, pitch, 1 + h), d, yaw, 0.80f + 0.22f * smoothstep(0, 0.3f, t));
        }
    for (int j = 0; j < nv; j++) pb_rows(base + j * n, base + (j + 1) * n, n, false);
    for (int j = 0; j <= nv; j++) pb_weld(base + j * n, base + j * n + n - 1);
    for (int i = 1; i < n; i++) pb_weld(base + nv * n, base + nv * n + i);
}

static void locs(HB* b) {
    // ropes in two layers, rooted all over the scalp and falling past the jaw
    int seg = b->lod == PL_HERO ? 6 : b->lod == PL_FULL ? 4 : 3, nn = b->lod == PL_HERO ? 8 : b->lod == PL_FULL ? 5 : 3;
    int count[2] = {b->lod <= PL_FULL ? 15 : b->lod == PL_MED ? 10 : 7, b->lod <= PL_FULL ? 14 : b->lod == PL_MED ? 9 : 6};
    for (int layer = 0; layer < 2; layer++)
        for (int i = 0; i < count[layer]; i++) {
            // the outer ropes hang in the gaps between the inner ones
            float u = (i + 0.5f * layer) / (count[0] - 1), yaw = lerpf(1.02f, TAU_F - 1.02f, u) + 0.03f * sinf(i * 3.1f + layer);
            // under a hat or a band they come out below its edge
            bool held = b->fit != FIT_LOOSE, close = b->lod <= PL_FULL;
            float deep = !close ? 0.90f : b->fit == FIT_HAT ? 0.885f : 0.94f;
            float edge = b->fit == FIT_BAND ? band_line(yaw) : rim_line(yaw), root = layer ? 0.98f : 0.62f, turn = 0.10f;
            if (held) {
                root = !close ? edge - 0.05f : b->fit == FIT_BAND ? edge + 0.05f : rim_top(yaw);
                turn = minf(0.10f, edge - (close ? 0.12f : 0.26f));
            }
            float back = smoothstep(0.4f, -0.6f, cosf(yaw)), len = 0.230f + 0.045f * back + 0.018f * sinf(i * 2.7f + layer) - HY * (0.0998f - sinf(turn));
            V3 p[8];
            float r[8];
            for (int k = 0; k < nn; k++) {
                float t = (float)k / (nn - 1), over = 0.5f;   // over the curve of the head, then straight down
                float pitch = lerpf(root, turn, minf(t / over, 1)), out = smoothstep(0, over, t);
                V3 q = skull(yaw + 0.04f * sinf(i * 1.9f) * t, pitch, lerpf(deep, (held ? 1.02f : 1.06f) + 0.035f * layer, held ? out * out : sqrtf(out)) + 0.025f * t);
                float fall = maxf(t - over, 0) / (1 - over);
                float zb = smoothstep(-0.12f, -0.20f, q.y - len * fall) * (1 - back);
                p[k] = v3(q.x * (1 - 0.18f * zb), q.y - len * fall, q.z - 0.050f * zb - 0.010f * fall);
                r[k] = (b->lod == PL_FAR ? 0.0265f : b->lod == PL_MED ? 0.0205f : 0.0142f) * (1 - 0.20f * t);
            }
            int base = pb_count();
            for (int k = 0; k < nn; k++) {
                V3 t = v3_norm(v3_sub(p[k < nn - 1 ? k + 1 : k], p[k > 0 ? k - 1 : k])), bx = v3_norm(v3_cross(t, v3(cosf(yaw), 0, -sinf(yaw)))), by = v3_cross(bx, t);
                for (int s = 0; s <= seg; s++) {
                    float a = TAU_F * s / seg;
                    pb_uv(v3_add(p[k], v3_add(v3_scale(bx, cosf(a) * r[k]), v3_scale(by, sinf(a) * r[k]))),
                          grey((layer ? 1.0f : 0.78f) * (0.92f + 0.08f * sinf(i * 1.3f))), (float)s / seg * 0.5f + k * 0.2f, k * 0.35f);
                }
            }
            for (int k = 0; k + 1 < nn; k++) pb_rows(base + (k + 1) * (seg + 1), base + k * (seg + 1), seg + 1, false);
            for (int k = 0; k < nn; k++) pb_weld(base + k * (seg + 1), base + k * (seg + 1) + seg);
            int c = pb_uv(v3(p[nn - 1].x, p[nn - 1].y - r[nn - 1], p[nn - 1].z), grey(0.8f), 0, 0);
            for (int s = 0; s < seg; s++) pb_tri(base + (nn - 1) * (seg + 1) + s + 1, base + (nn - 1) * (seg + 1) + s, c);
        }
}

// {strand, from, to (fractions to the hairline), width, lift, sway, turn}
static void fringe(HB* b, const float (*q)[7], int n) {
    for (int i = 0; i < n; i++) {
        if (b->lod == PL_MED && (i & 1) && n > 6) continue;
        float end = line_phi(b, 1, q[i][0]), wide = b->lod == PL_MED && n > 6 ? 1.5f : 1;
        Lock L = {1, q[i][0], end * q[i][1], end * q[i][2], q[i][3] * wide, q[i][4], q[i][5], q[i][6], 0, 0.55f};
        lock(b, &L);
    }
}

static void swept_top(HB* b, float w, float lift, int n) {
    // from the parting over to the far side, then the short side down from it
    for (int i = 0; i < n; i++) {
        float t = (i + 0.5f) / n, psi = lerpf(-0.10f, b->comb.len + 0.35f, t);
        Lock L = {-1, psi, i ? 0.05f : -0.02f, 1.05f + 0.12f * sinf(i * 2.1f), w, lift, 0.03f * (i & 1 ? 1 : -1), i < 2 ? -0.10f : 0.02f, 0, i ? 0.55f : 0.06f};
        lock(b, &L);
    }
}

static void pieces(HB* b, int row) {
    bool hat = b->fit == FIT_HAT;
    if (b->lod == PL_FAR && b->s->line != HL_FACE && b->style != 20 && b->style != 9 && b->style != 6 && b->style != 8) return;
    switch (b->style) {
        case 1: {   // short: two neat courses and a brushed fringe
            static const Course C[3] = {{0.06f, 0.52f, 7, 0.034f, 0.030f, 0.03f, 0.35f, 0}, {0.34f, 0.80f, 11, 0.028f, 0.030f, 0.03f, 0.4f, 0}, {0.62f, 1.015f, 15, 0.0225f, 0.024f, 0.02f, 0.4f, 0}};
            for (int i = 2; i >= 0; i--) course(b, &C[i], 0);
            break;
        }
        case 4: if (!hat) swept_top(b, 0.030f, 0.040f, 8); break;
        case 8: if (!hat) spikes(b); break;
        case 9: if (!hat) crest(b); break;
        case 11: if (!hat) swept_top(b, 0.026f, 0.022f, 7); break;
        case 12: {  // tousled: loose waves in three courses, a broken fringe falling over the forehead
            static const Course C[3] = {{0.03f, 0.60f, 8, 0.037f, 0.060f, 0.13f, 0.7f, 0.014f}, {0.32f, 0.88f, 12, 0.031f, 0.054f, 0.11f, 0.8f, 0.018f}, {0.62f, 1.075f, 17, 0.024f, 0.040f, 0.07f, 0.8f, 0.014f}};
            // locks that cross lie at clearly different heights, so one passes over the other
            static const float F[10][7] = {{-0.92f, 0.40f, 1.12f, 0.024f, 0.058f, 0.07f, 0.10f}, {-0.66f, 0.36f, 1.34f, 0.027f, 0.050f, -0.09f, 0.18f}, {-0.46f, 0.34f, 1.22f, 0.026f, 0.086f, 0.10f, 0.02f},
                                           {-0.24f, 0.32f, 1.37f, 0.029f, 0.056f, -0.10f, 0.22f}, {-0.06f, 0.30f, 1.30f, 0.027f, 0.098f, 0.11f, 0.16f}, {0.14f, 0.32f, 1.40f, 0.029f, 0.056f, -0.09f, 0.24f},
                                           {0.32f, 0.30f, 1.26f, 0.026f, 0.098f, 0.10f, 0.12f}, {0.52f, 0.34f, 1.33f, 0.027f, 0.054f, -0.08f, 0.14f}, {0.74f, 0.38f, 1.22f, 0.025f, 0.072f, 0.08f, 0.06f},
                                           {0.96f, 0.40f, 1.08f, 0.023f, 0.044f, -0.05f, 0.0f}};
            for (int i = 2; i >= 0; i--) course(b, &C[i], hat ? 0.95f : i == 2 ? 0.95f : 0);
            if (!hat) fringe(b, F, 10);
            break;
        }
        case 14: {  // pixie: feathered, the fringe swept across
            static const Course C[3] = {{0.05f, 0.55f, 8, 0.030f, 0.036f, 0.05f, 0.5f, 0.006f}, {0.34f, 0.84f, 12, 0.026f, 0.034f, 0.05f, 0.6f, 0.008f}, {0.62f, 1.10f, 16, 0.020f, 0.030f, 0.04f, 0.7f, 0.010f}};
            static const float F[7][7] = {{-0.80f, 0.30f, 1.22f, 0.021f, 0.046f, 0.02f, 0.34f}, {-0.58f, 0.28f, 1.34f, 0.023f, 0.052f, 0.02f, 0.44f}, {-0.36f, 0.26f, 1.36f, 0.024f, 0.056f, 0.02f, 0.46f},
                                          {-0.14f, 0.26f, 1.30f, 0.024f, 0.058f, 0.02f, 0.44f}, {0.08f, 0.28f, 1.22f, 0.023f, 0.054f, 0.02f, 0.38f}, {0.32f, 0.32f, 1.14f, 0.021f, 0.046f, 0.02f, 0.24f},
                                          {0.60f, 0.38f, 1.08f, 0.020f, 0.040f, 0.02f, 0.10f}};
            for (int i = 2; i >= 0; i--) course(b, &C[i], hat ? 0.9f : i == 2 ? 0.9f : 0);
            if (!hat) fringe(b, F, 7);
            break;
        }
        case 6: if (!hat) bun(b); break;
        case 20: locs(b); break;
        case 2: curtain(b, row, (Hang){0.112f, 0, 0.10f, 0.050f}); break;
        case 5: curtain(b, row, (Hang){0.262f, 0, 0.02f, 0.050f}); break;
        case 13: curtain(b, row, (Hang){0.270f, 0.045f, -0.02f, 0.080f}); break;
        case 19: curtain(b, row, (Hang){0.172f, 0, 0.06f, 0.060f}); break;
    }
}

// ------------------------------------------------------------------ build

void build_hair_style(int style) {
    for (int fit = 0; fit < HAIR_FITS; fit++)
        for (int lod = PL_COUNT - 1; lod >= 0; lod--) {
            PartMesh* pm = &g_pm.hair[style][fit][lod];
            // what shows under a hat or a band needs no close-up mesh of its own
            if (fit && lod == PL_HERO) { *pm = g_pm.hair[style][fit][PL_FULL]; continue; }
            HB b = {style, fit, lod, &ST[style], style_flow(style), comb_flow(style), {0x51f15eedu + style * 977}};
            pb_begin(NULL);
            int row = 0;
            if (cloud_of(style)) curl_cloud(&b, cloud_of(style));
            else row = cap(&b, b.s->line == HL_FACE ? OPEN[lod] : 9);
            if (style == 21 && fit != FIT_HAT) high_top(&b);
            pieces(&b, row);
            pm->tint = pb_end();
            pm->tint_tex = pm->dangle_tex = b.s->tex == TX_CURL ? HT_CURL : HT_STRAND;
            if (style == 3 || style == 23) dangles(&b, pm);
        }
}

// head-space height of each style's crown, for name tags and anything held over the head
float hair_top(int h) {
    static const float TOP[PEB_HAIRS] = {1, 1.1f, 1.12f, 1.08f, 1.14f, 1.12f, 1.36f, 1.32f, 1.38f, 1.52f, 1.03f, 1.08f, 1.21f, 1.12f, 1.13f, 1.42f, 1.08f, 1.07f, 1.12f, 1.11f, 1.12f, 1.5f, 1.1f, 1.1f};
    return HY * TOP[h];
}

// hats that swallow the crown press the hair flat under them
bool hat_covers_hair(int hat) { return hat == 1 || hat == 2 || hat == 3; }

// the highest hairline of the styles that hide the crown: above it nobody's scalp shows
float hairline_hi(float yaw) {
    float hi = -9;
    for (int st = 1; st < PEB_HAIRS; st++)
        if (!hair_bares_crown(st)) hi = maxf(hi, hairline(st, yaw));
    return hi;
}

bool hair_bares_crown(int hair) { return hair == 0 || hair == 17; }

// ------------------------------------------------------------------ textures
// strand tone around mid grey: fine streaks along v inside broader clumps, or small coils

Texture g_tex_strand, g_tex_curl;

void build_hair_textures(void) {
    enum { N = 64 };
    u8* px = pi_alloc(N * N * 4, 32, "hair texture");
    Rng r = {0x1234abcdu};
    float fine[N], clump[N];
    for (int i = 0; i < N; i++) { fine[i] = rng_f(&r); clump[i] = 0.5f + 0.3f * sinf(i * TAU_F * 3 / N + 0.7f) + 0.2f * sinf(i * TAU_F * 5 / N + 2.1f); }
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            // streaks drift sideways a little on their way down
            float sx = x + 2.2f * sinf(y * TAU_F / N) + 1.1f * sinf(y * TAU_F * 2 / N + 1.3f);
            int i0 = ((int)floorf(sx) % N + N) % N, i1 = (i0 + 1) % N;
            float t = sx - floorf(sx), f = lerpf(fine[i0], fine[i1], t), c = lerpf(clump[i0], clump[i1], t);
            u8 v = (u8)clampf(128 + 34 * (f - 0.5f) + 15 * (c - 0.5f), 0, 255);
            memset(&px[(y * N + x) * 4], v, 4);
        }
    tex_create_mip(&g_tex_strand, N, N, px, GX_TF_I8, true, 4);
    // coils: rings round scattered centres, wrapping at the edges
    float cx[40], cy[40];
    for (int i = 0; i < 40; i++) { cx[i] = rng_f(&r) * N; cy[i] = rng_f(&r) * N; }
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            float best = 1e9f, dx0 = 0, dy0 = 0;
            for (int i = 0; i < 40; i++) {
                float dx = fabsf(x - cx[i]), dy = fabsf(y - cy[i]);
                if (dx > N / 2) dx = N - dx;
                if (dy > N / 2) dy = N - dy;
                float d = dx * dx + dy * dy;
                if (d < best) { best = d; dx0 = x - cx[i]; dy0 = y - cy[i]; }
            }
            float d = sqrtf(best), ring = cosf(d * 1.35f + atan2f(dy0, dx0));
            u8 v = (u8)clampf(134 + 9 * ring - 2.6f * d, 0, 255);
            memset(&px[(y * N + x) * 4], v, 4);
        }
    tex_create_mip(&g_tex_curl, N, N, px, GX_TF_I8, true, 4);
    pi_free(px);
}
