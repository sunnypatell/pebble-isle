// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// peb face rasterizer: every feature is a signed distance shape evaluated over its
// bounding box only, composited premultiplied with ~1 texel of analytic antialiasing
#include "pebs_raster.h"

#include <math.h>
#include <string.h>

#if defined(GEKKO)
// broadway has no fsqrt; frsqrte plus two newton steps beats the libm call by a lot
static inline float fsq(float x) {
    if (x <= 1e-12f) return 0;
    float r;
    __asm__("frsqrte %0,%1" : "=f"(r) : "f"(x));
    r = r * (1.5f - 0.5f * x * r * r);
    r = r * (1.5f - 0.5f * x * r * r);
    return x * r;
}
#else
static inline float fsq(float x) { return x > 0 ? sqrtf(x) : 0; }
#endif

static inline float clamp01(float x) { return x < 0 ? 0 : (x > 1 ? 1 : x); }
static inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
static inline float sstep(float a, float b, float x) { float t = clamp01((x - a) / (b - a)); return t * t * (3 - 2 * t); }
static inline float fmaxf3(float a, float b, float c) { return fmaxf(a, fmaxf(b, c)); }

typedef struct { float r, g, b, a; } Col;
static Col col(int r, int g, int b, float a) { Col c = {r / 255.0f, g / 255.0f, b / 255.0f, a}; return c; }
static Col fcol(FrColor c, float a) { Col k = {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, a}; return k; }

// ------------------------------------------------------------------ shapes

typedef float (*SdfFn)(const void* s, float x, float y);
typedef struct { SdfFn f; const void* s; } Sdf;
static const Sdf NO_SDF = {0, 0};

typedef struct { float cx, cy, rx, ry, rot, rc, rs; } Ell;   // rc/rs: cached cos/sin of rot
static float sd_ell(const void* p, float x, float y) {
    const Ell* e = p;
    float px = x - e->cx, py = y - e->cy;
    if (e->rot != 0) {
        float c = e->rc, s = e->rs;
        float tx = c * px + s * py;
        py = -s * px + c * py;
        px = tx;
    }
    float ix = 1.0f / e->rx, iy = 1.0f / e->ry;
    float ax = px * ix, ay = py * iy;
    float k0 = fsq(ax * ax + ay * ay);
    float bx = ax * ix, by = ay * iy;
    float k1 = fsq(bx * bx + by * by);
    if (k1 < 1e-6f) return -fminf(e->rx, e->ry);
    return k0 * (k0 - 1.0f) / k1;
}

#define PL_MAX 72
typedef struct { int n; float x[PL_MAX], y[PL_MAX], w[PL_MAX]; } Poly;   // w = half width
static float sd_poly(const void* p, float x, float y) {
    const Poly* l = p;
    float best = 1e9f;
    for (int i = 0; i + 1 < l->n; i++) {
        float ax = l->x[i], ay = l->y[i], bx = l->x[i + 1] - ax, by = l->y[i + 1] - ay;
        float px = x - ax, py = y - ay;
        float bb = bx * bx + by * by;
        float h = bb > 1e-12f ? clamp01((px * bx + py * by) / bb) : 0;
        float dx = px - bx * h, dy = py - by * h;
        float d2 = dx * dx + dy * dy;
        float w = mixf(l->w[i], l->w[i + 1], h);
        // cheap reject: squared distance already beyond the current best
        float lim = best + w;
        if (lim > 0 && d2 > lim * lim) continue;
        float d = fsq(d2) - w;
        if (d < best) best = d;
    }
    return best;
}
static void poly_add(Poly* l, float x, float y, float w) {
    if (l->n >= PL_MAX) return;
    l->x[l->n] = x; l->y[l->n] = y; l->w[l->n] = w; l->n++;
}

// eye opening: ellipse cut by an upper and a lower lid curve. side mirrors the
// slopes so +slope always means "toward the outer corner"
typedef struct { Ell e; float top, tslope, tcurv, bot, bslope, bcurv, side; } EyeShape;
static float sd_eye(const void* p, float x, float y) {
    const EyeShape* s = p;
    float d = sd_ell(&s->e, x, y);
    float px = (x - s->e.cx), py = (y - s->e.cy);
    float xn = px / s->e.rx * s->side;
    float k = s->e.ry * s->side / s->e.rx;
    float yt = s->e.ry * (s->top + s->tslope * xn + s->tcurv * xn * xn);
    float gt = k * (s->tslope + 2 * s->tcurv * xn);
    float dt = (py - yt) / fsq(1 + gt * gt);
    float yb = s->e.ry * (s->bot + s->bslope * xn + s->bcurv * xn * xn);
    float gb = k * (s->bslope + 2 * s->bcurv * xn);
    float db = (yb - py) / fsq(1 + gb * gb);
    return fmaxf3(d, dt, db);
}

// open mouth: ellipse whose top is cut by a curve y = top + curv * xn^2
typedef struct { Ell e; float top, curv; } DShape;
static float sd_dshape(const void* p, float x, float y) {
    const DShape* s = p;
    float d = sd_ell(&s->e, x, y);
    float xn = (x - s->e.cx) / s->e.rx;
    float yt = s->e.cy + s->top + s->curv * xn * xn;
    float g = 2 * s->curv * xn / s->e.rx;
    return fmaxf(d, (y - yt) / fsq(1 + g * g));
}

// closed lips: a two-peaked bow above and a fuller curve below, drawn in to the corners
typedef struct { float cx, cy, hw, up, lo; } Lips;
static float sd_lips(const void* p, float x, float y) {
    const Lips* s = p;
    float t = fabsf(x - s->cx) / s->hw, py = y - s->cy;
    if (t > 1) return fsq((t - 1) * (t - 1) * s->hw * s->hw + py * py);
    float k = fsq(1 - t * t), dip = t / 0.24f;
    float h = py > 0 ? s->up * k * fsq(k) * (1 - 0.34f / (1 + dip * dip)) : s->lo * k;
    return (fabsf(py) - h) * (0.55f + 0.45f * k);
}

typedef struct { float cx, cy, r, rf, rot, rc, rs; } Star;
static float sd_star(const void* p, float x, float y) {
    const Star* s = p;
    float px = x - s->cx, py = y - s->cy;
    float c = s->rc, sn = s->rs;
    float tx = c * px + sn * py;
    py = -sn * px + c * py;
    px = tx;
    // iq's 5 point star, point up
    const float k1x = 0.809016994f, k1y = -0.587785252f;
    px = fabsf(px);
    float d1 = 2 * fmaxf(k1x * px + k1y * py, 0);
    px -= d1 * k1x; py -= d1 * k1y;
    float d2 = 2 * fmaxf(-k1x * px + k1y * py, 0);
    px -= d2 * -k1x; py -= d2 * k1y;
    px = fabsf(px);
    py -= s->r;
    float bax = s->rf * -k1y, bay = s->rf * k1x - 1;
    float h = (px * bax + py * bay) / (bax * bax + bay * bay);
    h = h < 0 ? 0 : (h > s->r ? s->r : h);
    float dx = px - bax * h, dy = py - bay * h;
    float l = fsq(dx * dx + dy * dy);
    return (py * bax - px * bay) > 0 ? l : -l;
}

// band around another shape's boundary, thicker toward the top (lash lines)
typedef struct { Sdf in; float w0, w1, y0, y1; } Ring;
static float sd_ring(const void* p, float x, float y) {
    const Ring* r = p;
    float w = mixf(r->w0, r->w1, sstep(r->y0, r->y1, y));
    return fabsf(r->in.f(r->in.s, x, y)) - w;
}
typedef struct { Sdf in; float k; } Grow;
static float sd_grow(const void* p, float x, float y) { const Grow* g = p; return g->in.f(g->in.s, x, y) - g->k; }
typedef struct { Sdf a, b; } Pair;

static float sd_inter(const void* p, float x, float y) {
    const Pair* u = p;
    return fmaxf(u->a.f(u->a.s, x, y), u->b.f(u->b.s, x, y));
}

// ------------------------------------------------------------------ target

static FaceTarget* T;
static float s_min_w;        // minimum stroke half-width in face units for the current target
static int s_side_only;      // sprites: draw only this side (0 = both)
static bool s_ink_only;      // sprites: eyes without their whites
static Col s_iris_hi = {146 / 255.0f, 98 / 255.0f, 66 / 255.0f, 1}, s_iris_lo = {70 / 255.0f, 46 / 255.0f, 36 / 255.0f, 1};

static void bbox_of(Sdf s, float* b);   // fwd

// paint options
typedef struct {
    Col c, c2;             // c2 used for a vertical gradient from gy0 (c2) to gy1 (c)
    float gy0, gy1;
    float soft;            // extra feather in face units (blush)
    Sdf clip;              // coverage *= inside(clip)
    bool mask;             // write coverage to the mask instead of color
    bool grad;
} Paint;

static Paint P(Col c) { Paint p; memset(&p, 0, sizeof p); p.c = c; return p; }

// one shape, several paint layers sharing a single distance evaluation per texel:
// a plain fill (inset by k) or a ring band around the edge (half width w0..w1 over y0..y1)
typedef struct { int ring; float k, w0, w1, y0, y1; const Paint* p; } Layer;

static inline void put(FaceTarget* t, int idx, float cov, const Col* c, bool mask) {
    if (mask) {
        uint8_t* m = &t->mask[idx];
        int v = (int)(cov * 255 + 0.5f);
        if (v > *m) *m = (uint8_t)v;
        return;
    }
    float a = c->a * cov;
    uint8_t* d8 = &t->rgba[idx * 4];
    float inv = 1 - a;
    d8[0] = (uint8_t)(c->r * a * 255 + d8[0] * inv + 0.5f);
    d8[1] = (uint8_t)(c->g * a * 255 + d8[1] * inv + 0.5f);
    d8[2] = (uint8_t)(c->b * a * 255 + d8[2] * inv + 0.5f);
    d8[3] = (uint8_t)(a * 255 + d8[3] * inv + 0.5f);
}

static inline float layer_d(const Layer* l, float d, float y) {
    if (!l->ring) return d + l->k;
    return fabsf(d) - mixf(l->w0, l->w1, sstep(l->y0, l->y1, y));
}

#define MAXL 4
static void draw_layers(Sdf s, float bx0, float by0, float bx1, float by1, const Layer* L, int nl) {
    FaceTarget* t = T;
    float pad = 0.03f, soft = 0;
    for (int k = 0; k < nl; k++) {
        soft = fmaxf(soft, L[k].p->soft);
        if (L[k].ring) pad = fmaxf(pad, fmaxf(L[k].w0, L[k].w1) + 0.01f);
        if (L[k].p->mask && !t->mask) return;
    }
    pad += soft;
    bx0 -= pad; by0 -= pad; bx1 += pad; by1 += pad;
    int W = t->w, H = t->h;
    float dyf, j0f, j1f;
    if (t->planar) {
        dyf = (t->y1 - t->y0) / H;
        j0f = (t->y1 - by1) / dyf; j1f = (t->y1 - by0) / dyf;
    } else {
        dyf = 2 * FR_PITCH_SPAN / H;
        j0f = (FR_PITCH_SPAN - by1) / dyf; j1f = (FR_PITCH_SPAN - by0) / dyf;
    }
    int j0 = (int)floorf(j0f), j1 = (int)ceilf(j1f);
    if (j0 < 0) j0 = 0;
    if (j1 > H) j1 = H;
    if (j1 <= j0) return;
    // one column range for the whole box (its widest row)
    int i0, i1;
    float maxdx;
    if (t->planar) {
        maxdx = (t->x1 - t->x0) / W;
        i0 = (int)floorf((bx0 - t->x0) / maxdx); i1 = (int)ceilf((bx1 - t->x0) / maxdx);
    } else {
        float ya = FR_PITCH_SPAN - j0 * dyf, yb = FR_PITCH_SPAN - j1 * dyf;
        float cmin = fmaxf(fminf(cosf(ya), cosf(yb)), 0.2f);
        maxdx = 2 * FR_YAW_SPAN / W;
        float x0 = bx0 < 0 ? bx0 / cmin : bx0, x1 = bx1 > 0 ? bx1 / cmin : bx1;
        i0 = (int)floorf((x0 + FR_YAW_SPAN) / maxdx);
        i1 = (int)ceilf((x1 + FR_YAW_SPAN) / maxdx);
    }
    if (i0 < 0) i0 = 0;
    if (i1 > W) i1 = W;
    if (i1 <= i0) return;
    const float xs = 2 * FR_YAW_SPAN / W;
    for (int jb = j0; jb < j1; jb += 4) {
        int je = jb + 4 < j1 ? jb + 4 : j1;
        // per row: position, texel size and gradient colors
        float ry[4] = {0}, rc[4] = {0}, raa[4] = {0};
        Col rcol[4][MAXL];
        for (int j = jb; j < je; j++) {
            int q = j - jb;
            float dxf;
            if (t->planar) { ry[q] = t->y1 - (j + 0.5f) * dyf; rc[q] = 1; dxf = maxdx; }
            else { ry[q] = FR_PITCH_SPAN - (j + 0.5f) * dyf; rc[q] = cosf(ry[q]); dxf = xs * rc[q]; }
            raa[q] = 0.5f * (dxf + dyf) * 1.1f;
            for (int k = 0; k < nl; k++) {
                const Paint* pt = L[k].p;
                Col c = pt->c;
                if (pt->grad) {
                    float g = sstep(pt->gy0, pt->gy1, ry[q]);
                    c.r = mixf(pt->c2.r, pt->c.r, g); c.g = mixf(pt->c2.g, pt->c.g, g);
                    c.b = mixf(pt->c2.b, pt->c.b, g); c.a = mixf(pt->c2.a, pt->c.a, g);
                }
                rcol[q][k] = c;
            }
        }
        float yc = FR_PITCH_SPAN - (jb + (je - jb) * 0.5f) * dyf;
        if (t->planar) yc = t->y1 - (jb + (je - jb) * 0.5f) * dyf;
        float cc = t->planar ? 1 : cosf(yc);
        float bdx = t->planar ? maxdx : xs * cc;
        int qc = (je - jb) / 2;
        float half = 2.3f * fsq(bdx * bdx + dyf * dyf) + raa[qc] + soft;
        for (int ib = i0; ib < i1; ib += 4) {
            int ie = ib + 4 < i1 ? ib + 4 : i1;
            float xc = t->planar ? t->x0 + (ib + (ie - ib) * 0.5f) * bdx : (-FR_YAW_SPAN + (ib + (ie - ib) * 0.5f) * xs) * cc;
            float dc = s.f(s.s, xc, yc);
            // classify per layer: 0 outside, 1 fully inside, 2 needs per-texel work
            int cls[MAXL], any = 0, eval = 0;
            for (int k = 0; k < nl; k++) {
                float e = L[k].ring ? fabsf(dc) - fmaxf(L[k].w0, L[k].w1) : dc + L[k].k;
                if (e > half) cls[k] = 0;
                else if (!L[k].ring && e < -half && !L[k].p->clip.f) { cls[k] = 1; any = 1; }
                else { cls[k] = 2; any = 1; eval = 1; }
            }
            if (!any) continue;
            if (t->occ) {
                int cw = W / FR_CELL;
                t->occ[(jb / FR_CELL) * cw + ib / FR_CELL] = 1;
                t->occ[((je - 1) / FR_CELL) * cw + (ie - 1) / FR_CELL] = 1;
            }
            for (int j = jb; j < je; j++) {
                int q = j - jb;
                float y = ry[q], aa = raa[q];
                for (int i = ib; i < ie; i++) {
                    int idx = j * W + i;
                    float d = 0, x = 0;
                    if (eval) {
                        x = t->planar ? t->x0 + (i + 0.5f) * bdx : (-FR_YAW_SPAN + (i + 0.5f) * xs) * rc[q];
                        d = s.f(s.s, x, y);
                    }
                    for (int k = 0; k < nl; k++) {
                        if (cls[k] == 0) continue;
                        const Paint* pt = L[k].p;
                        float cov = 1;
                        if (cls[k] == 2) {
                            float a2 = aa + pt->soft;
                            float e = layer_d(&L[k], d, y);
                            if (e > a2) continue;
                            cov = clamp01(0.5f - e / a2);
                            if (pt->soft > 0) cov = cov * cov * (3 - 2 * cov);
                            if (pt->clip.f) cov *= clamp01(0.5f - pt->clip.f(pt->clip.s, x, y) / a2);
                            if (cov <= 0.002f) continue;
                        }
                        put(t, idx, cov, &rcol[q][k], pt->mask);
                    }
                }
            }
        }
    }
}

static void draw(Sdf s, float bx0, float by0, float bx1, float by1, const Paint* pt) {
    Layer l = {0, 0, 0, 0, 0, 0, pt};
    draw_layers(s, bx0, by0, bx1, by1, &l, 1);
}

static void draw_auto(Sdf s, const Paint* pt) {
    float b[4];
    bbox_of(s, b);
    draw(s, b[0], b[1], b[2], b[3], pt);
}

// bounding boxes: shapes carry their own extents through these helpers
typedef struct { const void* s; float b[4]; } BoxReg;
static BoxReg s_boxes[64];
static int s_nbox;
static void reg_box(const void* s, float x0, float y0, float x1, float y1) {
    if (s_nbox >= 64) s_nbox = 0;
    BoxReg* r = &s_boxes[s_nbox++];
    r->s = s; r->b[0] = x0; r->b[1] = y0; r->b[2] = x1; r->b[3] = y1;
}
static void bbox_of(Sdf s, float* b) {
    for (int i = s_nbox - 1; i >= 0; i--)
        if (s_boxes[i].s == s.s) { memcpy(b, s_boxes[i].b, sizeof(float) * 4); return; }
    b[0] = -1; b[1] = -1; b[2] = 1; b[3] = 1;
}

static Sdf ell_sdf(Ell* e) {
    e->rc = cosf(e->rot); e->rs = sinf(e->rot);
    float r = fmaxf(e->rx, e->ry);
    reg_box(e, e->cx - r, e->cy - r, e->cx + r, e->cy + r);
    Sdf s = {sd_ell, e};
    return s;
}
static Sdf poly_sdf(Poly* l) {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (int i = 0; i < l->n; i++) {
        if (l->w[i] < s_min_w) l->w[i] = s_min_w;
        float w = l->w[i];
        x0 = fminf(x0, l->x[i] - w); x1 = fmaxf(x1, l->x[i] + w);
        y0 = fminf(y0, l->y[i] - w); y1 = fmaxf(y1, l->y[i] + w);
    }
    reg_box(l, x0, y0, x1, y1);
    Sdf s = {sd_poly, l};
    return s;
}

// ------------------------------------------------------------------ style tables

typedef struct {
    float ex, ey, rx, ry, rot;   // eye opening (right eye mirrored to -ex)
    float top, tcurv, bot, bcurv;
    bool white;
    float prx, pry;              // pupil / iris radii
    float out, lash, low;        // outline half width, extra top thickness factor, bottom line factor
    int lashes;                  // flick lashes at the outer corner
    int kind;                    // pupil look: 0 iris, 1 dot, 2 bright iris, 3 star glint
    float mrx, mry;              // dot styles: region the dot may roam
} EyeStyle;

// restrained, natural eyes: horizontal openings, the iris tucked under the lids
static const EyeStyle EYES[FR_EYE_STYLES] = {
    // classic
    {0.309f, -0.03f, 0.131f, 0.098f, 0.03f, 0.96f, -0.16f, -0.86f, 0.2f, true, 0.079f, 0.089f, 0.0088f, 1.35f, 0.32f, 0, 0},
    // dot: simple dark ovals
    {0.299f, -0.03f, 0.054f, 0.075f, 0.00f, 2, 0, -2, 0, false, 0.057f, 0.079f, 0.0f, 0.0f, 0.0f, 0, 1, 0.086f, 0.102f},
    // round: open and friendly
    {0.309f, -0.03f, 0.121f, 0.110f, 0.00f, 2, 0, -2, 0, true, 0.075f, 0.084f, 0.0088f, 1.5f, 0.4f, 0, 0},
    // almond: long with a slight lift
    {0.314f, -0.02f, 0.145f, 0.085f, 0.09f, 0.88f, -0.3f, -0.78f, 0.42f, true, 0.074f, 0.084f, 0.0085f, 1.7f, 0.22f, 0, 0},
    // hooded: calm, heavy lids
    {0.309f, -0.035f, 0.133f, 0.103f, -0.02f, 0.66f, -0.1f, -0.86f, 0.18f, true, 0.079f, 0.093f, 0.0088f, 1.6f, 0.3f, 0, 0},
    // lashes: classic with soft flicks
    {0.309f, -0.03f, 0.132f, 0.100f, 0.05f, 0.96f, -0.15f, -0.86f, 0.2f, true, 0.079f, 0.089f, 0.0088f, 1.6f, 0.3f, 2, 0},
    // bright (unlock): clear colored irises with a glint
    {0.309f, -0.03f, 0.136f, 0.107f, 0.03f, 0.98f, -0.15f, -0.88f, 0.2f, true, 0.089f, 0.099f, 0.0088f, 1.45f, 0.32f, 1, 2},
    // star (unlock): a star glint in each pupil
    {0.309f, -0.03f, 0.133f, 0.103f, 0.02f, 0.98f, -0.16f, -0.88f, 0.2f, true, 0.086f, 0.096f, 0.0088f, 1.35f, 0.32f, 0, 3},
    // narrow
    {0.31f, -0.03f, 0.142f, 0.078f, 0.03f, 0.92f, -0.2f, -0.8f, 0.25f, true, 0.07f, 0.078f, 0.0085f, 1.45f, 0.3f, 0, 0},
    // wide set, calm
    {0.335f, -0.035f, 0.125f, 0.095f, 0.0f, 0.94f, -0.12f, -0.86f, 0.2f, true, 0.078f, 0.088f, 0.0085f, 1.35f, 0.3f, 0, 0},
    // downturned outer corners
    {0.31f, -0.03f, 0.134f, 0.096f, -0.09f, 0.94f, -0.14f, -0.86f, 0.22f, true, 0.078f, 0.088f, 0.0088f, 1.4f, 0.3f, 0, 0},
    // upturned
    {0.31f, -0.025f, 0.138f, 0.09f, 0.15f, 0.92f, -0.22f, -0.82f, 0.3f, true, 0.076f, 0.086f, 0.0088f, 1.5f, 0.3f, 0, 0},
    // large and round
    {0.31f, -0.03f, 0.14f, 0.118f, 0.0f, 2, 0, -2, 0, true, 0.082f, 0.092f, 0.0088f, 1.4f, 0.32f, 0, 0},
    // monolid
    {0.315f, -0.025f, 0.142f, 0.072f, 0.06f, 0.7f, -0.04f, -0.84f, 0.2f, true, 0.074f, 0.08f, 0.0085f, 1.7f, 0.2f, 0, 0},
    // soft lashes
    {0.31f, -0.03f, 0.13f, 0.1f, 0.03f, 0.96f, -0.15f, -0.86f, 0.2f, true, 0.079f, 0.089f, 0.0088f, 1.7f, 0.3f, 1, 0},
    // deep set
    {0.305f, -0.045f, 0.128f, 0.092f, 0.0f, 0.82f, -0.1f, -0.86f, 0.18f, true, 0.078f, 0.088f, 0.0095f, 1.9f, 0.3f, 0, 0},
};

static const Col INK = {52 / 255.0f, 40 / 255.0f, 44 / 255.0f, 1};
#define MOUTH_Y (-0.53f)
#define BROW_DY 0.175f

// ------------------------------------------------------------------ pupils

static void pupil_draw(int kind, float cx, float cy, float rx, float ry, Sdf clip) {
    static Ell iris, pup, glow, h1, h2;
    static Star star;
    Paint p;
    iris = (Ell){cx, cy, rx, ry, 0};
    Sdf si = ell_sdf(&iris);
    switch (kind) {
        case 0: {
            // a clear iris (lighter below), a dark pupil and one specular dot
            p = P(s_iris_hi); p.c2 = s_iris_lo; p.grad = true;
            p.gy0 = cy + ry * 0.75f; p.gy1 = cy - ry * 0.55f; p.clip = clip;
            draw_auto(si, &p);
            pup = (Ell){cx, cy + ry * 0.03f, rx * 0.44f, ry * 0.46f, 0};
            p = P(col(20, 14, 18, 1)); p.clip = clip;
            draw_auto(ell_sdf(&pup), &p);
            h1 = (Ell){cx - rx * 0.3f, cy + ry * 0.3f, rx * 0.2f, ry * 0.19f, 0};
            p = P(col(255, 255, 255, 1)); p.clip = clip;
            draw_auto(ell_sdf(&h1), &p);
            break;
        }
        case 1: {
            p = P(col(44, 34, 38, 1)); p.clip = clip;
            draw_auto(si, &p);
            h1 = (Ell){cx - rx * 0.3f, cy + ry * 0.32f, rx * 0.28f, ry * 0.22f, 0};
            p = P(col(255, 255, 255, 0.9f)); p.clip = clip;
            draw_auto(ell_sdf(&h1), &p);
            break;
        }
        case 2: {
            // the same natural iris, brighter below with a second glint
            p = P(s_iris_hi); p.c2 = s_iris_lo; p.grad = true;
            p.gy0 = cy + ry * 0.75f; p.gy1 = cy - ry * 0.7f; p.clip = clip;
            draw_auto(si, &p);
            pup = (Ell){cx, cy + ry * 0.02f, rx * 0.44f, ry * 0.46f, 0};
            p = P(col(20, 16, 20, 1)); p.clip = clip;
            draw_auto(ell_sdf(&pup), &p);
            glow = (Ell){cx, cy - ry * 0.55f, rx * 0.6f, ry * 0.25f, 0};
            Col gc = s_iris_hi;
            gc.r = mixf(gc.r, 1, 0.45f); gc.g = mixf(gc.g, 1, 0.45f); gc.b = mixf(gc.b, 1, 0.45f); gc.a = 0.4f;
            p = P(gc); p.clip = clip; p.soft = rx * 0.25f;
            draw_auto(ell_sdf(&glow), &p);
            h1 = (Ell){cx - rx * 0.3f, cy + ry * 0.32f, rx * 0.26f, ry * 0.22f, 0};
            p = P(col(255, 255, 255, 1)); p.clip = clip;
            draw_auto(ell_sdf(&h1), &p);
            h2 = (Ell){cx + rx * 0.36f, cy - ry * 0.3f, rx * 0.1f, rx * 0.1f, 0};
            draw_auto(ell_sdf(&h2), &p);
            break;
        }
        case 3: {
            p = P(col(70, 52, 70, 1)); p.c2 = col(34, 26, 44, 1); p.grad = true;
            p.gy0 = cy + ry * 0.8f; p.gy1 = cy - ry * 0.8f; p.clip = clip;
            draw_auto(si, &p);
            star = (Star){cx, cy - ry * 0.02f, ry * 0.62f, 0.44f, 0};
            star.rc = cosf(star.rot); star.rs = sinf(star.rot);
            reg_box(&star, star.cx - star.r, star.cy - star.r, star.cx + star.r, star.cy + star.r);
            Sdf ss = {sd_star, &star};
            p = P(col(255, 204, 70, 1)); p.c2 = col(255, 244, 190, 1); p.grad = true;
            p.gy0 = cy + ry * 0.5f; p.gy1 = cy - ry * 0.5f; p.clip = clip;
            draw_auto(ss, &p);
            h1 = (Ell){cx - rx * 0.42f, cy + ry * 0.42f, rx * 0.14f, rx * 0.13f, 0};
            p = P(col(255, 255, 255, 1)); p.clip = clip;
            draw_auto(ell_sdf(&h1), &p);
            break;
        }
    }
}

static void pupil_at(int style, float cx, float cy, float scale, Sdf clip) {
    const EyeStyle* st = &EYES[style];
    pupil_draw(st->kind, cx, cy, st->prx * scale, st->pry * scale, clip);
}

// ------------------------------------------------------------------ eyes

typedef struct {
    int mode;          // 0 open, 1 blink line, 2 happy arc, 3 squeeze chevron, 4 spiral
    float scale, sx, sy;
    float top, tslope, tcurv, bot, bslope, bcurv;
    float lid_boost;   // thicker lid line (sleepy, determined)
} EyeState;

static EyeState eye_state(const FaceSpec* f, int side) {
    const EyeStyle* st = &EYES[f->eyes % FR_EYE_STYLES];
    EyeState s;
    memset(&s, 0, sizeof s);
    s.scale = 1; s.sx = 1; s.sy = 1;
    s.top = st->top; s.tcurv = st->tcurv; s.bot = st->bot; s.bcurv = st->bcurv;
    switch (f->face) {
        case FR_HAPPY:   // smiling eyes: cheeks push the lower lids up
            s.bot = -0.32f; s.bcurv = 0.5f; s.bslope = 0.1f;
            break;
        case FR_GRIN: s.mode = 2; break;
        case FR_SURPRISED: s.scale = 1.08f; s.sy = 1.18f; s.top = 2; s.bot = -2; break;
        case FR_SAD:
            s.top = fminf(s.top, 0.6f); s.tslope = -0.38f; s.tcurv = -0.1f;
            break;
        case FR_DETERMINED:
            s.top = fminf(s.top, 0.4f); s.tslope = 0.32f; s.tcurv = -0.08f;
            s.bot = fmaxf(s.bot, -0.7f); s.bcurv = 0.25f; s.lid_boost = 0.3f;
            break;
        case FR_DIZZY: s.mode = 4; break;
        case FR_SLEEPY: s.top = fminf(s.top, 0.0f); s.tslope = -0.08f; s.tcurv = -0.05f; s.lid_boost = 0.4f; break;
        case FR_WINK: if (side > 0) s.mode = 2; else { s.bot = -0.4f; s.bcurv = 0.4f; } break;
        case FR_SHOUT: s.mode = 3; break;
        default: break;
    }
    if (f->blink && (s.mode == 0)) s.mode = 1;
    return s;
}

static void eye_shape(const FaceSpec* f, int side, const EyeState* es, EyeShape* out) {
    const EyeStyle* st = &EYES[f->eyes % FR_EYE_STYLES];
    out->e.cx = side * st->ex;
    out->e.cy = st->ey;
    out->e.rx = (st->white ? st->rx : st->mrx) * es->scale * es->sx;
    out->e.ry = (st->white ? st->ry : st->mry) * es->scale * es->sy;
    out->e.rot = side * st->rot;
    out->e.rc = cosf(out->e.rot); out->e.rs = sinf(out->e.rot);
    out->top = es->top; out->tslope = es->tslope; out->tcurv = es->tcurv;
    out->bot = es->bot; out->bslope = es->bslope; out->bcurv = es->bcurv;
    out->side = (float)side;
}

static void eye_closed(const FaceSpec* f, int side, const EyeState* es) {
    const EyeStyle* st = &EYES[f->eyes % FR_EYE_STYLES];
    float cx = side * st->ex, cy = st->ey;
    float w = fmaxf(st->rx, 0.07f) * 1.0f;
    float lw = 0.0095f;
    static Poly l[2];
    Poly* p = &l[side > 0];
    p->n = 0;
    Paint pt = P(INK);
    if (es->mode == 1) {           // blink: closed lid following the lower lash line
        for (int i = 0; i <= 10; i++) {
            float t = i / 10.0f * 2 - 1;
            poly_add(p, cx + t * w, cy - st->ry * 0.2f - 0.018f * (1 - t * t) + side * t * 0.006f, lw * (1.0f - 0.4f * t * t));
        }
        draw_auto(poly_sdf(p), &pt);
    } else if (es->mode == 2) {    // smiling shut: gentle upward arc
        for (int i = 0; i <= 12; i++) {
            float t = i / 12.0f * 2 - 1;
            poly_add(p, cx + t * w * 0.95f, cy - 0.02f + 0.034f * (1 - t * t), lw * 1.05f * (1.0f - 0.35f * t * t));
        }
        draw_auto(poly_sdf(p), &pt);
    } else if (es->mode == 3) {    // squeezed shut
        float ix = cx - side * w * 0.5f, ox = cx + side * w * 0.7f;
        poly_add(p, ox, cy + 0.038f, lw * 0.75f);
        poly_add(p, ix, cy - 0.004f, lw * 1.1f);
        poly_add(p, ox, cy - 0.045f, lw * 0.75f);
        draw_auto(poly_sdf(p), &pt);
    } else if (es->mode == 4) {    // dizzy spiral, opposite spin per eye
        float b = 0.0078f, turns = 2.4f;
        int n = 56;
        for (int i = 0; i < n; i++) {
            float th = (float)i / (n - 1) * turns * 6.2831853f;
            float r = b * th + 0.003f;
            float a = th * side + 1.0f;
            poly_add(p, cx + cosf(a) * r, cy + sinf(a) * r * 0.95f, lw * (0.6f + 0.35f * (float)i / n));
        }
        draw_auto(poly_sdf(p), &pt);
    }
}

static void eye_open(const FaceSpec* f, int side, const EyeState* es) {
    int si = f->eyes % FR_EYE_STYLES;
    const EyeStyle* st = &EYES[si];
    static EyeShape shp[2];
    static Grow inner[2];
    static Poly lash[2];
    EyeShape* e = &shp[side > 0];
    eye_shape(f, side, es, e);
    float ow = fmaxf(st->out, s_min_w);
    float lb = 1 + st->lash + es->lid_boost;
    float bx = e->e.rx + ow * lb + 0.004f, by = e->e.ry + ow * lb + 0.004f;
    Sdf se = {sd_eye, e};
    Grow* g = &inner[side > 0];
    g->in = se; g->k = -ow * 0.8f;
    reg_box(g, e->e.cx - bx, e->e.cy - by, e->e.cx + bx, e->e.cy + by);
    Sdf sin_ = {sd_grow, g};
    Paint pw = P(col(252, 252, 250, 1));
    pw.c2 = col(228, 231, 238, 1); pw.grad = true;
    pw.gy0 = e->e.cy + e->e.ry * 0.95f; pw.gy1 = e->e.cy + e->e.ry * 0.2f;
    Paint pm = P(col(0, 0, 0, 1)); pm.mask = true;
    Paint pi = P(INK);
    Layer L[3];
    int nl = 0;
    float w0 = fmaxf(ow * st->low * 0.45f, s_min_w * 0.6f);
    Layer lr = {1, 0, w0, ow * lb, e->e.cy - e->e.ry * 0.15f, e->e.cy + e->e.ry * 0.45f, &pi};
    if (st->white && !s_ink_only) L[nl++] = (Layer){0, 0, 0, 0, 0, 0, &pw};
    L[nl++] = (Layer){0, ow * 0.8f, 0, 0, 0, 0, &pm};
    if (st->white && !f->bake_pupils) L[nl++] = lr;
    draw_layers(se, e->e.cx - bx, e->e.cy - by, e->e.cx + bx, e->e.cy + by, L, nl);
    if (f->bake_pupils) {
        float lx = f->look_x * fmaxf(0, e->e.rx - st->prx) * 0.62f;
        float ly = f->look_y * fmaxf(0, e->e.ry - st->pry * 0.6f) * 0.4f;
        pupil_at(si, e->e.cx + lx, st->ey + ly, 1, sin_);
        if (st->white) draw_layers(se, e->e.cx - bx, e->e.cy - by, e->e.cx + bx, e->e.cy + by, &lr, 1);
    }
    if (st->white) {
        Paint p = P(INK);
        if (st->lashes) {
            Poly* l = &lash[side > 0];
            for (int k = 0; k < st->lashes; k++) {
                l->n = 0;
                float ex = e->e.cx + side * e->e.rx * (0.86f - 0.18f * k);
                float ey = e->e.cy + e->e.ry * (0.42f + 0.28f * k);
                float dx = side * (0.75f - 0.2f * k), dy = 0.62f + 0.3f * k;
                float len = 0.03f - 0.006f * k;
                poly_add(l, ex, ey, ow * 0.9f);
                poly_add(l, ex + dx * len, ey + dy * len, ow * 0.3f);
                draw_auto(poly_sdf(l), &p);
            }
        }
    }
}

static void eye_side(const FaceSpec* f, int side) {
    if (s_side_only && side != s_side_only) return;
    EyeState es = eye_state(f, side);
    if (es.mode == 0) eye_open(f, side, &es);
    else eye_closed(f, side, &es);
}

static void eyes(const FaceSpec* f) {
    eye_side(f, -1);
    eye_side(f, 1);
}

// ------------------------------------------------------------------ brows

static void brow_pose(const FaceSpec* f, int side, float* dy, float* rot, float* arch) {
    *dy = 0; *rot = 0; *arch = 0;
    switch (f->face) {
        case FR_HAPPY: *dy = 0.018f; *rot = 0.04f; break;
        case FR_GRIN: *dy = 0.025f; *rot = 0.05f; break;
        case FR_SURPRISED: *dy = 0.05f; *arch = 0.012f; break;
        case FR_SAD: *dy = 0.012f; *rot = 0.26f; break;
        case FR_DETERMINED: *dy = -0.014f; *rot = -0.25f; break;
        case FR_DIZZY: *dy = side < 0 ? 0.03f : -0.008f; *rot = side < 0 ? 0.18f : -0.14f; break;
        case FR_SLEEPY: *dy = -0.012f; *rot = 0.06f; break;
        case FR_WINK: *dy = side > 0 ? -0.018f : 0.02f; *rot = side > 0 ? -0.08f : 0.04f; break;
        case FR_SHOUT: *dy = -0.006f; *rot = -0.34f; break;
        default: break;
    }
}

static void brows(const FaceSpec* f) {
    static Poly pl[2];
    const EyeStyle* es = &EYES[f->eyes % FR_EYE_STYLES];
    Col c = fcol(f->brow, 1);
    Paint p = P(c);
    int style = f->brows % FR_BROW_STYLES;
    for (int side = -1; side <= 1; side += 2) {
        if (s_side_only && side != s_side_only) continue;
        float dy, rot, arch;
        brow_pose(f, side, &dy, &rot, &arch);
        float bx = side * (es->ex + 0.01f), by = es->ey + BROW_DY + dy + (es->ry - 0.066f) * 0.7f;
        float r = -side * rot;   // positive rot lifts the inner end
        float cr = cosf(r), sr = sinf(r);
#define BP(u, v, w) do { float lx = (u), ly = (v); \
            poly_add(l, bx + side * (cr * lx - sr * ly * side), by + (sr * lx * side + cr * ly), (w)); } while (0)
        Poly* l = &pl[side > 0];
        l->n = 0;
        switch (style) {
            case 0:   // natural arch
                for (int i = 0; i <= 8; i++) {
                    float t = i / 8.0f * 2 - 1;
                    BP(t * 0.092f, (0.016f + arch) * (1 - t * t) + 0.004f * t, 0.0118f * (1 - 0.5f * (t > 0 ? t * t : 0) - 0.05f * t * t));
                }
                draw_auto(poly_sdf(l), &p);
                break;
            case 1:   // straight and strong
                for (int i = 0; i <= 4; i++) {
                    float t = i / 4.0f * 2 - 1;
                    BP(t * 0.09f, (0.006f + arch) * (1 - t * t) - 0.004f * t, 0.0165f - 0.004f * t);
                }
                draw_auto(poly_sdf(l), &p);
                break;
            case 2:   // soft and short
                for (int i = 0; i <= 4; i++) {
                    float t = i / 4.0f * 2 - 1;
                    BP(t * 0.06f, (0.008f + arch) * (1 - t * t), 0.0125f * (1 - 0.3f * t * t));
                }
                draw_auto(poly_sdf(l), &p);
                break;
            case 3:   // angled, tapering out
                for (int i = 0; i <= 6; i++) {
                    float t = i / 6.0f * 2 - 1;
                    BP(t * 0.095f, 0.02f * (t + 1) * 0.5f + arch * (1 - t * t) - 0.004f, 0.0175f * (1 - (t + 1) * 0.33f));
                }
                draw_auto(poly_sdf(l), &p);
                break;
            case 4:   // bushy: one thick stroke with a ragged edge
                for (int i = 0; i <= 12; i++) {
                    float t = i / 12.0f * 2 - 1;
                    BP(t * 0.096f, (0.014f + arch) * (1 - t * t) + 0.002f * sinf(i * 2.7f), 0.0215f * (1 - 0.42f * (t > 0 ? t * t : 0.35f * t * t)) * (1 + 0.13f * sinf(i * 4.1f)));
                }
                draw_auto(poly_sdf(l), &p);
                break;
            default: {   // {half length, arch, slope, width, outer taper}
                static const float BS[7][5] = {
                    {0.092f, 0.018f, 0.004f, 0.008f, 0.5f},     // thin arch
                    {0.102f, 0.007f, -0.002f, 0.0275f, 0.40f},  // thick, straight, set low
                    {0.085f, 0.03f, 0.0f, 0.011f, 0.4f},        // rounded
                    {0.095f, 0.012f, 0.022f, 0.014f, 0.6f},     // sharp angle
                    {0.066f, 0.006f, 0.0f, 0.019f, 0.3f},       // short and thick
                    {0.09f, 0.014f, 0.006f, 0.013f, 0.55f},     // feathered
                    {0.09f, 0.002f, -0.012f, 0.012f, 0.35f},    // flat, a little down
                };
                const float* q = BS[(style - 5) % 7];
                if (style == 6) by -= 0.014f;
                for (int i = 0; i <= 8; i++) {
                    float t = i / 8.0f * 2 - 1;
                    BP(t * q[0], (q[1] + arch) * (1 - t * t) + q[2] * t * 0.5f, q[3] * (1 - q[4] * (t > 0 ? t * t : 0)));
                }
                Paint pq = p;
                if (style == 10) pq.c.a = 0.85f;
                draw_auto(poly_sdf(l), &pq);
                break;
            }
        }
#undef BP
    }
}

// ------------------------------------------------------------------ mouth

static void lip_line(float cx, float cy, float hw, float depth, float w, float tilt, const Paint* p) {
    static Poly l;
    l.n = 0;
    for (int i = 0; i <= 10; i++) {
        float t = i / 10.0f * 2 - 1;
        poly_add(&l, cx + t * hw, cy - depth * (1 - t * t) + tilt * t, w * (1 - 0.35f * t * t));
    }
    draw_auto(poly_sdf(&l), p);
}

// the hint of shade under the lower lip
static void lip_shade(float cx, float cy, float hw, const Paint* p) {
    static Ell under;
    under = (Ell){cx, cy, hw * 0.52f, 0.010f, 0};
    Paint soft = *p;
    soft.c.a = 0.17f;
    soft.soft = 0.014f;
    draw_auto(ell_sdf(&under), &soft);
}

static void mouth_line(float cx, float cy, float hw, float depth, float w, float tilt, const Paint* p) {
    lip_line(cx, cy, hw, depth, w, tilt, p);
    if (cy > MOUTH_Y - 0.03f) lip_shade(cx, cy - depth - 0.036f, hw, p);
}

// sheer colour, so it suits every skin, inside a thin darker outline that keeps the edge clean
static void mouth_lips(float cx, float cy, float hw, float up, float lo, float w, const Paint* ink) {
    static Lips l;
    static Ring rg;
    static Ell sheen;
    lip_shade(cx, cy - lo - 0.018f, hw, ink);
    l = (Lips){cx, cy, hw, up, lo};
    reg_box(&l, cx - hw, cy - lo, cx + hw, cy + up);
    Sdf s = {sd_lips, &l};
    Paint p = P(col(184, 104, 98, 0.54f));
    p.c2 = col(158, 82, 80, 0.54f); p.grad = true; p.gy0 = cy + up * 0.6f; p.gy1 = cy - lo * 0.5f;
    draw_auto(s, &p);
    sheen = (Ell){cx + hw * 0.13f, cy - lo * 0.56f, hw * 0.38f, lo * 0.17f, 0};
    Paint ph = P(col(255, 236, 230, 0.20f)); ph.soft = 0.008f; ph.clip = s;
    draw_auto(ell_sdf(&sheen), &ph);
    rg.in = s; rg.w0 = rg.w1 = s_min_w * 0.9f; rg.y0 = 0; rg.y1 = 1;
    reg_box(&rg, cx - hw - 0.01f, cy - lo - 0.01f, cx + hw + 0.01f, cy + up + 0.01f);
    Sdf sr = {sd_ring, &rg};
    Paint po = P(col(118, 56, 56, 0.48f));
    draw_auto(sr, &po);
    lip_line(cx, cy + 0.001f, hw * 1.02f, up * 0.12f, w, 0, ink);
}

static void mouth_open(float cx, float cy, float rx, float ry, float top_curv, bool tongue, bool teeth) {
    static DShape d;
    static Ell tg;
    static Ring rg;
    d.e = (Ell){cx, cy, rx, ry, 0};
    d.top = ry * 0.18f; d.curv = top_curv;
    reg_box(&d, cx - rx, cy - ry, cx + rx, cy + ry);
    Sdf sd = {sd_dshape, &d};
    Paint p = P(col(120, 46, 54, 1));
    p.c2 = col(84, 28, 38, 1); p.grad = true; p.gy0 = cy + ry * 0.2f; p.gy1 = cy - ry * 0.4f;
    draw_auto(sd, &p);
    if (teeth) {
        static Ell te;
        te = (Ell){cx, cy + ry * 0.12f, rx * 0.96f, ry * 0.3f, 0};
        Paint pt = P(col(252, 250, 246, 1)); pt.clip = sd;
        draw_auto(ell_sdf(&te), &pt);
    }
    if (tongue) {
        tg = (Ell){cx + rx * 0.06f, cy - ry * 0.66f, rx * 0.55f, ry * 0.45f, 0};
        Paint pt = P(col(222, 112, 120, 1)); pt.clip = sd;
        draw_auto(ell_sdf(&tg), &pt);
    }
    rg.in = sd; rg.w0 = 0.0075f; rg.w1 = 0.0085f; rg.y0 = cy - ry; rg.y1 = cy + ry;
    if (rg.w0 < s_min_w) rg.w0 = rg.w1 = s_min_w;
    reg_box(&rg, cx - rx - 0.02f, cy - ry - 0.02f, cx + rx + 0.02f, cy + ry + 0.02f);
    Sdf sr = {sd_ring, &rg};
    Paint po = P(col(104, 48, 50, 1));
    draw_auto(sr, &po);
}

// closed smile showing a neat row of teeth (the unlockable "dazzle" adds a glint)
static void mouth_teeth(float cx, float cy, float hw, bool glint) {
    static Pair lens;
    static Ell top, bot, gl;
    static Ring rg;
    top = (Ell){cx, cy + 0.075f, hw * 1.25f, 0.105f, 0};
    bot = (Ell){cx, cy - 0.005f, hw, 0.034f, 0};
    lens.a = ell_sdf(&top); lens.b = ell_sdf(&bot);
    Sdf s = {sd_inter, &lens};
    // the intersection lives inside the lower ellipse
    reg_box(&lens, cx - hw - 0.01f, cy - 0.045f, cx + hw + 0.01f, cy + 0.03f);
    Paint p = P(col(252, 250, 246, 1));
    draw(s, cx - hw, cy - 0.045f, cx + hw, cy + 0.03f, &p);
    rg.in = s; rg.w0 = rg.w1 = fmaxf(0.0072f, s_min_w); rg.y0 = 0; rg.y1 = 1;
    Sdf sr = {sd_ring, &rg};
    Paint po = P(col(110, 52, 54, 1));
    draw(sr, cx - hw - 0.02f, cy - 0.06f, cx + hw + 0.02f, cy + 0.04f, &po);
    if (glint) {
        static Star st;
        st = (Star){cx + hw * 1.15f, cy + 0.035f, 0.024f, 0.38f, 0.2f};
            st.rc = cosf(st.rot); st.rs = sinf(st.rot);
        reg_box(&st, st.cx - 0.03f, st.cy - 0.03f, st.cx + 0.03f, st.cy + 0.03f);
        Sdf ss = {sd_star, &st};
        Paint pg = P(col(255, 255, 255, 1));
        draw_auto(ss, &pg);
        gl = (Ell){cx + hw * 1.15f, cy + 0.035f, 0.016f, 0.016f, 0};
        Paint ph = P(col(255, 250, 200, 0.5f)); ph.soft = 0.012f;
        draw_auto(ell_sdf(&gl), &ph);
    }
}

static void mouth(const FaceSpec* f) {
    float cy = MOUTH_Y, cx = 0;
    Paint ink = P(col(110, 52, 54, 1));
    switch (f->face) {
        case FR_HAPPY: mouth_open(cx, cy + 0.012f, 0.106f, 0.056f, 0.014f, false, true); return;
        case FR_GRIN: mouth_open(cx, cy + 0.016f, 0.132f, 0.088f, 0.024f, true, true); return;
        case FR_SURPRISED: {
            static Ell o; static Ring r;
            o = (Ell){cx, cy - 0.012f, 0.047f, 0.058f, 0};
            Paint p = P(col(100, 36, 46, 1));
            draw_auto(ell_sdf(&o), &p);
            r.in = ell_sdf(&o); r.w0 = r.w1 = fmaxf(0.0075f, s_min_w); r.y0 = 0; r.y1 = 1;
            reg_box(&r, o.cx - 0.06f, o.cy - 0.07f, o.cx + 0.06f, o.cy + 0.07f);
            Sdf sr = {sd_ring, &r};
            Paint po = P(col(104, 48, 50, 1));
            draw_auto(sr, &po);
            return;
        }
        case FR_SAD: mouth_line(cx, cy - 0.010f, 0.092f, -0.026f, 0.0100f, 0, &ink); return;
        case FR_DETERMINED: mouth_line(cx, cy - 0.004f, 0.098f, -0.009f, 0.0108f, 0, &ink); return;
        case FR_DIZZY: {
            static Poly l;
            l.n = 0;
            for (int i = 0; i <= 18; i++) {
                float t = i / 18.0f * 2 - 1;
                poly_add(&l, cx + t * 0.092f, cy + 0.014f * sinf(t * 8.0f), 0.0095f);
            }
            draw_auto(poly_sdf(&l), &ink);
            return;
        }
        case FR_SLEEPY: {
            static Ell o;
            o = (Ell){cx, cy - 0.004f, 0.026f, 0.021f, 0};
            Paint p = P(col(110, 44, 52, 1));
            draw_auto(ell_sdf(&o), &p);
            return;
        }
        case FR_WINK: mouth_line(cx + 0.008f, cy + 0.010f, 0.104f, 0.033f, 0.0105f, 0.014f, &ink); return;
        case FR_SHOUT: mouth_open(cx, cy - 0.02f, 0.116f, 0.118f, -0.01f, true, true); return;
        default: break;
    }
    switch (f->mouth % FR_MOUTH_STYLES) {
        case 0: mouth_line(cx, cy + 0.010f, 0.102f, 0.030f, 0.0102f, 0, &ink); break;          // gentle smile
        case 1: mouth_open(cx, cy + 0.01f, 0.088f, 0.050f, 0.012f, false, true); break;        // open smile
        case 2: mouth_line(cx + 0.01f, cy + 0.006f, 0.096f, 0.018f, 0.0102f, 0.019f, &ink); break;  // smirk
        case 3: mouth_line(cx, cy, 0.084f, 0.005f, 0.0100f, 0, &ink); break;                    // neutral
        case 4: mouth_open(cx, cy + 0.014f, 0.114f, 0.064f, 0.022f, true, true); break;         // big grin
        case 5: mouth_teeth(cx, cy + 0.006f, 0.104f, true); break;                             // dazzle (unlock)
        case 6: mouth_lips(cx, cy, 0.122f, 0.032f, 0.056f, 0.0085f, &ink); break;              // full lips, relaxed
        case 7: mouth_line(cx, cy + 0.006f, 0.070f, 0.022f, 0.0098f, 0, &ink); break;          // small smile
        case 8: mouth_line(cx, cy + 0.012f, 0.122f, 0.038f, 0.0105f, 0, &ink); break;            // wide smile
        case 9: mouth_line(cx - 0.01f, cy + 0.006f, 0.092f, 0.016f, 0.0100f, -0.019f, &ink); break;   // smirk, other side
        case 10: mouth_line(cx, cy, 0.090f, -0.003f, 0.0085f, 0, &ink); break;                // thin line
        case 11: mouth_lips(cx, cy, 0.056f, 0.022f, 0.034f, 0.0078f, &ink); break;            // pout
    }
}

// ------------------------------------------------------------------ cheeks, nose, facial hair, glasses

static void nose(const FaceSpec* f, float ey);

static void cheeks(const FaceSpec* f) {
    const EyeStyle* es = &EYES[f->eyes % FR_EYE_STYLES];
    float cy = es->ey - 0.19f;
    if (f->extra & FR_BLUSH) {
        static Ell b[2];
        for (int s = 0; s < 2; s++) {
            b[s] = (Ell){(s ? 1 : -1) * 0.4f, cy - 0.04f, 0.085f, 0.045f, 0};
            Paint p = P(col(236, 110, 120, 0.26f)); p.soft = 0.03f;
            draw_auto(ell_sdf(&b[s]), &p);
        }
    }
    if (f->extra & FR_FRECKLES) {
        static Ell d[8];
        static const float fx[4] = {0.2f, 0.26f, 0.32f, 0.25f}, fy[4] = {0.0f, 0.025f, -0.005f, -0.035f};
        for (int s = 0; s < 2; s++)
            for (int k = 0; k < 4; k++) {
                Ell* e = &d[s * 4 + k];
                *e = (Ell){(s ? 1 : -1) * fx[k], cy + 0.03f + fy[k], 0.0085f, 0.008f, 0};
                Paint p = P(col(150, 92, 64, 0.5f));
                draw_auto(ell_sdf(e), &p);
            }
    }
    if (f->extra & FR_LINES) {
        static Poly fold[2], crow[2][2];
        Paint p = P(col(120, 70, 56, 0.28f));
        for (int s = 0; s < 2; s++) {
            float sd = s ? 1.0f : -1.0f;
            fold[s].n = 0;
            for (int i = 0; i <= 5; i++) {
                float t = i / 5.0f;
                poly_add(&fold[s], sd * (0.1f + 0.05f * t + 0.012f * sinf(t * 3.1f)), -0.28f - t * 0.24f, 0.0065f * (1 - 0.5f * t));
            }
            draw_auto(poly_sdf(&fold[s]), &p);
            for (int k = 0; k < 2; k++) {
                Poly* c = &crow[s][k];
                c->n = 0;
                float ox = sd * (es->ex + es->rx + 0.018f), oy = es->ey + 0.01f - k * 0.026f;
                poly_add(c, ox, oy, 0.005f);
                poly_add(c, ox + sd * 0.036f, oy + (k ? -0.012f : 0.01f), 0.003f);
                draw_auto(poly_sdf(c), &p);
            }
        }
    }
    if (f->nose != 0xff) nose(f, es->ey);
}

// noses are mostly geometry (lit like the face); the texture only adds a faint shadow under
// the tip, or draws the nose itself for the line and dot styles and at small sizes
static void nose(const FaceSpec* f, float ey) {
    int st = f->nose % 8;
    float ny = ey - 0.255f;
    Paint shade = P(col(150, 86, 70, 0.1f));
    shade.soft = 0.014f;
    static Ell tip;
    if (st < 6) {
        tip = (Ell){0, ny - 0.012f, 0.03f, 0.011f, 0};
        draw_auto(ell_sdf(&tip), &shade);
    }
    static Poly l;
    Paint ink = P(col(132, 76, 62, 0.42f));
    if (st == 6 || (f->bake_pupils && st < 6)) {
        // a single soft side line, the classic minimal nose
        l.n = 0;
        poly_add(&l, -0.006f, ey - 0.13f, 0.0045f);
        poly_add(&l, -0.014f, ny - 0.0f, 0.0055f);
        poly_add(&l, 0.006f, ny - 0.012f, 0.005f);
        poly_add(&l, 0.018f, ny - 0.004f, 0.0035f);
        if (f->bake_pupils) ink.c.a = 0.3f;
        draw_auto(poly_sdf(&l), &ink);
    } else if (st == 7) {
        static Ell d[2];
        for (int k = 0; k < 2; k++) {
            d[k] = (Ell){(k ? 1 : -1) * 0.016f, ny, 0.0075f, 0.0055f, 0};
            draw_auto(ell_sdf(&d[k]), &ink);
        }
    }
}

static void mustache(const FaceSpec* f) {
    if (f->extra & FR_MOLE_BIT) {
        static Ell m;
        m = (Ell){0.27f, MOUTH_Y + 0.12f, 0.011f, 0.01f, 0};
        Paint p = P(col(92, 58, 48, 0.85f));
        draw_auto(ell_sdf(&m), &p);
    }
}

static void glasses(const FaceSpec* f) {
    if (!(f->extra & FR_GLASSES)) return;
    const EyeStyle* es = &EYES[f->eyes % FR_EYE_STYLES];
    static Ell lens[2];
    static Ring rim[2];
    static Poly arm[2], bridge, glint[2];
    Col frame = col(56, 52, 60, 1);
    for (int s = 0; s < 2; s++) {
        float side = s ? 1.0f : -1.0f;
        lens[s] = (Ell){side * es->ex, es->ey + 0.004f, fmaxf(es->rx, 0.07f) + 0.04f, fmaxf(es->ry, 0.05f) + 0.04f, 0};
        Paint pl = P(col(210, 232, 250, 0.14f));
        draw_auto(ell_sdf(&lens[s]), &pl);
        glint[s].n = 0;
        float gx = side * es->ex + lens[s].rx * 0.6f, gy = es->ey + lens[s].ry * 0.6f;
        poly_add(&glint[s], gx, gy, 0.006f);
        poly_add(&glint[s], gx + lens[s].rx * 0.14f, gy - lens[s].ry * 0.24f, 0.0045f);
        Paint pg = P(col(255, 255, 255, 0.5f));
        draw_auto(poly_sdf(&glint[s]), &pg);
        rim[s].in = ell_sdf(&lens[s]);
        rim[s].w0 = rim[s].w1 = fmaxf(0.0085f, s_min_w); rim[s].y0 = 0; rim[s].y1 = 1;
        reg_box(&rim[s], lens[s].cx - lens[s].rx - 0.03f, lens[s].cy - lens[s].ry - 0.03f, lens[s].cx + lens[s].rx + 0.03f, lens[s].cy + lens[s].ry + 0.03f);
        Sdf sr = {sd_ring, &rim[s]};
        Paint pf = P(frame);
        draw_auto(sr, &pf);
        arm[s].n = 0;
        poly_add(&arm[s], side * (es->ex + lens[s].rx - 0.004f), es->ey + 0.02f, 0.0085f);
        poly_add(&arm[s], side * 0.78f, es->ey + 0.04f, 0.008f);
        draw_auto(poly_sdf(&arm[s]), &pf);
    }
    bridge.n = 0;
    for (int i = 0; i <= 6; i++) {
        float t = i / 6.0f * 2 - 1;
        float x = t * (es->ex - lens[0].rx + 0.004f);
        poly_add(&bridge, x, es->ey + 0.02f + 0.016f * (1 - t * t), 0.008f);
    }
    Paint pf = P(frame);
    draw_auto(poly_sdf(&bridge), &pf);
}

// ------------------------------------------------------------------ public

static void begin(FaceTarget* t) {
    T = t;
    s_nbox = 0;
    float tex = t->planar ? (t->x1 - t->x0) / t->w : 2 * FR_YAW_SPAN / t->w;
    s_min_w = t->bold > 0 ? t->bold * tex : 0;
}

void fr_clear(FaceTarget* t) {
    int n = t->w * t->h;
    FrColor bg = t->bg;
    uint8_t r = (uint8_t)(bg.r * bg.a / 255), g = (uint8_t)(bg.g * bg.a / 255), b = (uint8_t)(bg.b * bg.a / 255);
    if (t->occ && t->occ_valid && bg.a == 0) {
        // only the cells the last raster touched need wiping
        int cw = t->w / FR_CELL, ch = t->h / FR_CELL;
        for (int cy = 0; cy < ch; cy++)
            for (int cx = 0; cx < cw; cx++) {
                if (!t->occ[cy * cw + cx]) continue;
                for (int y = cy * FR_CELL; y < (cy + 1) * FR_CELL; y++) {
                    memset(&t->rgba[(y * t->w + cx * FR_CELL) * 4], 0, FR_CELL * 4);
                    if (t->mask) memset(&t->mask[y * t->w + cx * FR_CELL], 0, FR_CELL);
                }
                t->occ[cy * cw + cx] = 0;
            }
        return;
    }
    for (int i = 0; i < n; i++) {
        uint8_t* p = &t->rgba[i * 4];
        p[0] = r; p[1] = g; p[2] = b; p[3] = bg.a;
    }
    if (t->mask) memset(t->mask, 0, n);
    if (t->occ) { memset(t->occ, 0, (t->w / FR_CELL) * (t->h / FR_CELL)); t->occ_valid = true; }
}

void fr_face_step(const FaceSpec* f, FaceTarget* t, int step) {
    begin(t);
    switch (step) {
        case 0: cheeks(f); break;
        case 1: mouth(f); mustache(f); break;
        case 2: eye_side(f, -1); break;
        case 3: eye_side(f, 1); break;
        case 4: brows(f); break;
        case 5: glasses(f); break;
    }
}

void fr_face(const FaceSpec* f, FaceTarget* t) {
    for (int i = 0; i < FR_FACE_STEPS; i++) fr_face_step(f, t, i);
}

void fr_part(int kind, const FaceSpec* f, FaceTarget* t) {
    begin(t);
    if (kind == 0) eyes(f);
    else if (kind == 1) brows(f);
    else mouth(f);
}

void fr_pupil(int style, FaceTarget* t, float cx, float cy) {
    begin(t);
    pupil_at(style % FR_EYE_STYLES, cx, cy, 1, NO_SDF);
}

float fr_eye_period(int style) { return 2 * EYES[style % FR_EYE_STYLES].ex; }

void fr_eye_info(const FaceSpec* f, FrEyeInfo* out) {
    const EyeStyle* st = &EYES[f->eyes % FR_EYE_STYLES];
    out->ex = st->ex; out->ey = st->ey;
    float rx = st->white ? st->rx : st->mrx, ry = st->white ? st->ry : st->mry;
    out->range_x = fmaxf(0, rx - st->prx) * 0.62f;
    out->range_y = fmaxf(0, ry - st->pry * 0.6f) * 0.4f;
    for (int s = 0; s < 2; s++) {
        EyeState es = eye_state(f, s ? 1 : -1);
        out->open[s] = es.mode == 0;
    }
}

// ------------------------------------------------------------------ sprites

void fr_eye_metrics(int style, FrEyeMetrics* m) {
    const EyeStyle* st = &EYES[style % FR_EYE_STYLES];
    m->ex = st->ex; m->ey = st->ey; m->rx = st->rx; m->ry = st->ry;
    m->prx = st->prx; m->pry = st->pry; m->mrx = st->mrx; m->mry = st->mry;
    m->kind = st->kind; m->white = st->white;
    float rx = st->white ? st->rx : st->mrx, ry = st->white ? st->ry : st->mry;
    m->range_x = fmaxf(0, rx - st->prx) * 0.62f;
    m->range_y = fmaxf(0, ry - st->pry * 0.6f) * 0.4f;
}

void fr_eye_one(const FaceSpec* f, bool ink_only, FaceTarget* t) {
    begin(t);
    s_side_only = 1;
    s_ink_only = ink_only;
    eye_side(f, 1);
    s_side_only = 0;
    s_ink_only = false;
}

void fr_brow_one(const FaceSpec* f, FaceTarget* t) {
    begin(t);
    s_side_only = 1;
    brows(f);
    s_side_only = 0;
}

void fr_brow_center(int eye_style, float* x, float* y) {
    const EyeStyle* es = &EYES[eye_style % FR_EYE_STYLES];
    *x = es->ex + 0.01f;
    *y = es->ey + BROW_DY + (es->ry - 0.066f) * 0.7f;
}

void fr_brow_pose(int face, int side, float* dy, float* rot, float* arch) {
    FaceSpec f;
    memset(&f, 0, sizeof f);
    f.face = (uint8_t)face;
    brow_pose(&f, side, dy, rot, arch);
}

void fr_pupil_col(int kind, FrColor hi, FrColor lo, FaceTarget* t) {
    begin(t);
    s_iris_hi = fcol(hi, 1);
    s_iris_lo = fcol(lo, 1);
    pupil_draw(kind, (t->x0 + t->x1) * 0.5f, (t->y0 + t->y1) * 0.5f, FR_PUPIL_RX, FR_PUPIL_RY, NO_SDF);
}

// ------------------------------------------------------------------ facial hair
// density maps in head angles (yaw across, pitch up): a shape per style whose edge is broken up by
// noise stretched along the growth, so it ends in hairs instead of an outline

static float hash2(int x, int y) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return ((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}
static float vnoise(float x, float y) {
    float fx = floorf(x), fy = floorf(y);
    int ix = (int)fx, iy = (int)fy;
    float tx = x - fx, ty = y - fy;
    tx = tx * tx * (3 - 2 * tx); ty = ty * ty * (3 - 2 * ty);
    return mixf(mixf(hash2(ix, iy), hash2(ix + 1, iy), tx), mixf(hash2(ix, iy + 1), hash2(ix + 1, iy + 1), tx), ty);
}

typedef struct { float x, y; } Knot;
static float curve(const Knot* k, int n, float x) {
    if (x <= k[0].x) return k[0].y;
    for (int i = 1; i < n; i++)
        if (x <= k[i].x) return mixf(k[i - 1].y, k[i].y, sstep(0, 1, (x - k[i - 1].x) / (k[i].x - k[i - 1].x)));
    return k[n - 1].y;
}
#define CURVE(k, x) curve(k, (int)(sizeof(k) / sizeof(k[0])), x)

// positive inside the hair, in radians from its edge. the chin is measured across the face rather
// than by angle, which would pinch it to a point under the jaw
static float jaw_density(int kind, float a, float p) {
    static const Knot UNDER[] = {{0, -1.42f}, {0.5f, -1.32f}, {0.9f, -1.02f}, {1.25f, -0.76f}, {1.5f, -0.52f}};
    static const Knot CHEEK[] = {{0.05f, -0.640f}, {0.13f, -0.70f}, {0.21f, -0.66f}, {0.31f, -0.50f}, {0.6f, -0.42f}, {1.0f, -0.32f}, {1.22f, -0.10f}, {1.36f, 0.10f}, {1.5f, 0.14f}};
    static const Knot PAD[] = {{-1.36f, 0.095f}, {-1.25f, 0.140f}, {-1.10f, 0.166f}, {-0.95f, 0.172f}, {-0.80f, 0.168f}, {-0.70f, 0.160f}};
    static const Knot PAD_TOP[] = {{0.030f, -0.655f}, {0.060f, -0.725f}, {0.100f, -0.755f}, {0.145f, -0.765f}, {0.175f, -0.815f}};
    static const Knot RING_TOP[] = {{0.030f, -0.636f}, {0.080f, -0.662f}, {0.140f, -0.655f}, {0.190f, -0.610f}, {0.235f, -0.520f}};
    static const Knot RING[] = {{-1.38f, 0.080f}, {-1.26f, 0.140f}, {-1.10f, 0.190f}, {-0.90f, 0.225f}, {-0.76f, 0.240f}, {-0.64f, 0.245f}, {-0.50f, 0.250f}};
    float x = sinf(a) * cosf(p) * (1 - 0.21f * sstep(-0.05f, -1.35f, p));
    switch (kind) {
        case FR_FH_STRAP: return fminf(fminf(p - CURVE(UNDER, a), CURVE(UNDER, a) + mixf(0.30f, 0.17f, sstep(0.1f, 0.8f, a)) + 0.55f * sstep(1.15f, 1.4f, a) - p), 1.45f - a);
        case FR_FH_CHIN: return fminf(fminf(1.4f * (CURVE(PAD, p) - x), CURVE(PAD_TOP, x) - p), p + 1.35f);
        case FR_FH_GOATEE:
            // full right up to the lower lip: a bare patch inside the ring would read as teeth
            return fminf(fminf(1.5f * (CURVE(RING, p) - x), p + 1.37f), CURVE(RING_TOP, x) - p);
        default: return fminf(fminf(p - CURVE(UNDER, a), CURVE(CHEEK, a) - p), 1.46f - a);
    }
}

static float lip_density(int kind, float a, float p) {
    static const Knot TOP[] = {{0, -0.385f}, {0.05f, -0.372f}, {0.16f, -0.385f}, {0.25f, -0.445f}, {0.31f, -0.53f}};
    static const Knot LOW[] = {{0, -0.462f}, {0.10f, -0.478f}, {0.20f, -0.500f}, {0.27f, -0.535f}, {0.31f, -0.56f}};
    float d = fminf(fminf(CURVE(TOP, a) - p, p - CURVE(LOW, a)), 0.30f - a);
    if (kind == FR_FH_CHIN) d = fminf(d, 0.235f - a);
    if (kind == FR_FH_GOATEE) d = fmaxf(d, fminf(fminf(a - 0.210f, 0.315f - a), -0.42f - p));   // runs down to the chin
    return d;
}

void fr_fhair(int kind, bool lip, int w, int h, float yaw, float top, float bottom, uint8_t* rgba) {
    // coverage at full density: a trimmed beard lets a little skin through
    static const float A[FR_FH_COUNT] = {1.0f, 1.0f, 0.86f, 1.0f, 0.95f, 1.0f, 1.0f};
    // hairs across a radian: finer than two texels each, a whole beard turns into swirls
    float per_rad = lip ? 80 : yaw > 1 ? 27 : 62;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            float x = ((i + 0.5f) / w * 2 - 1) * yaw, y = mixf(top, bottom, (j + 0.5f) / h), a = fabsf(x);
            float s, l;   // across and along the growth
            if (lip) { s = y * 1.0f + 0.35f * a; l = a; }
            else { float t = sstep(0.1f, 1.4f, a); s = x * mixf(1.0f + 0.25f * (y + 1.4f), 0.75f, t) - (x < 0 ? -1 : 1) * 0.55f * t * (y - top); l = y; }   // down and toward the chin
            float fine = vnoise(s * per_rad + 40, l * (lip ? 16 : 12) + 40), wide = vnoise(s * 19 + 90, l * 5 + 90);
            float d = lip ? lip_density(kind, a, y) : jaw_density(kind, a, y);
            float soft = lip ? 0.028f : 0.046f;
            float e = d + (fine - 0.55f) * soft * 1.1f + (wide - 0.5f) * soft * 0.5f;
            float cov = sstep(-soft * 0.55f, soft * 0.75f, e) * A[kind];
            if (kind == FR_FH_CHIN && lip) {
                // the owner's faint moustache: a shadow, lighter at the philtrum
                cov = sstep(-0.045f, 0.055f, d + (fine - 0.5f) * 0.02f) * (0.36f + 0.14f * fine) * (0.55f + 0.45f * sstep(0, 0.09f, a));
            }
            if (kind == FR_FH_STUBBLE) cov = sstep(-0.10f, 0.14f, d) * (0.25f + 0.13f * hash2(i, j));   // sheer tone with a fine grain
            float lum = 0.70f + 0.30f * fine + 0.12f * (wide - 0.5f);
            uint8_t* o = &rgba[(j * w + i) * 4];
            o[0] = o[1] = o[2] = (uint8_t)(clamp01(lum) * cov * 255);
            o[3] = (uint8_t)(cov * 255);
        }
}

void fr_extra(int kind, const FaceSpec* f, FaceTarget* t) {
    begin(t);
    FaceSpec g = *f;
    g.nose = 0xff;
    switch (kind) {
        case FR_X_CHEEKS: g.extra = f->extra & (FR_BLUSH | FR_FRECKLES); cheeks(&g); break;
        case FR_X_LINES: g.extra = FR_LINES; cheeks(&g); break;
        case FR_X_NOSE: nose(f, EYES[f->eyes % FR_EYE_STYLES].ey); break;
        case FR_X_MOLE: {
            static Ell m;
            m = (Ell){0.27f, MOUTH_Y + 0.12f, 0.011f, 0.01f, 0};
            Paint p = P(col(255, 255, 255, 1));
            draw_auto(ell_sdf(&m), &p);
            break;
        }
    }
}
