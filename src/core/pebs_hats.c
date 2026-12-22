// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// peb headwear, glasses and earrings. hats that cover the crown sit on the head or on hair pressed
// flat, with a rim that turns in to the skin; the rest are fitted to each hairstyle's own surface
#include "pebs_internal.h"

#include "mem.h"

static const int SEG[PL_COUNT] = {36, 20, 10, 8};
static const int SMALL[PL_COUNT] = {12, 7, 4, 3};
// a coarse head's facets cut under its true surface, so rims reach deeper there: how far a rim turns
// in, as a fraction of the head's radius, and how far a hat on top sinks into the hair
static const float LIP[PL_COUNT] = {0.985f, 0.970f, 0.930f, 0.880f}, SINK[PL_COUNT] = {0.003f, 0.005f, 0.010f, 0.016f};

// ------------------------------------------------------------------ rims and shells

typedef struct { float front, side, back; } Rim;
static float rim_at(Rim r, float yaw) {
    float a1 = (r.front - r.back) * 0.5f, m = (r.front + r.back) * 0.5f;
    return (m + r.side) * 0.5f + a1 * cosf(yaw) + (m - r.side) * 0.5f * cosf(2 * yaw);
}

// what a hat rests on, as a fraction of the head's radius: skin, or hair pressed under it. coarse
// levels stand further off to clear the flatter facets
static float sit(bool haired, int lod) {
    static const float HAIR[PL_COUNT] = {0.041f, 0.041f, 0.072f, 0.082f}, GAP[PL_COUNT] = {0.018f, 0.026f, 0.040f, 0.050f};
    return 1 + (haired ? HAIR[lod] : 0) + GAP[lod];
}

// a dome over the head: an ellipsoid that never comes closer to the head than its rim does
typedef struct { Rim rim; V3 c, r; } Dome;

static float dome_f(const Dome* d, float yaw, float pitch, float low) {
    V3 q = skull(yaw, pitch, 1);
    V3 a = v3(q.x / d->r.x, q.y / d->r.y, q.z / d->r.z), o = v3(d->c.x / d->r.x, d->c.y / d->r.y, d->c.z / d->r.z);
    float aa = v3_dot(a, a), ao = v3_dot(a, o), f = (ao + sqrtf(maxf(ao * ao - aa * (v3_dot(o, o) - 1), 0))) / aa;
    float t = smoothstep(0, 0.45f, pitch - rim_at(d->rim, yaw));
    return maxf(lerpf(low, f, t), low);
}

// rows from the lip under the rim up to the crown. panels > 0 shades the seams between them
static void dome(const Dome* d, bool haired, int lod, int nv, float tu, float tv, int panels) {
    int nu = SEG[lod], base = pb_count();
    float low = sit(haired, lod);
    for (int j = -1; j <= nv; j++)
        for (int i = 0; i <= nu; i++) {
            float yaw = ((float)i / nu * 2 - 1) * PI_F, r = rim_at(d->rim, yaw), t = maxf(j, 0) / (float)nv;
            float pitch = lerpf(r, 0.5f * PI_F, powf(t, 0.95f)), f = j < 0 ? LIP[lod] : dome_f(d, yaw, pitch, low);
            if (j < 0) pitch -= 0.02f;
            float seam = panels ? powf(fabsf(cosf(yaw * panels * 0.5f)), 24) : 0;
            float sh = j < 0 ? 0.5f : (0.88f + 0.12f * smoothstep(0, 0.25f, t)) * (1 - 0.10f * seam);
            pb_uv(skull(yaw, pitch, f), grey(sh), yaw / TAU_F * tu, t * tv);
        }
    for (int j = 0; j <= nv; j++) pb_rows(base + j * (nu + 1), base + (j + 1) * (nu + 1), nu + 1, false);
    for (int j = 0; j <= nv + 1; j++) pb_weld(base + j * (nu + 1), base + j * (nu + 1) + nu);
    for (int i = 1; i <= nu; i++) pb_weld(base + (nv + 1) * (nu + 1), base + (nv + 1) * (nu + 1) + i);
}

// a band around the head between two heights over the rim line: under edge, outer face, top edge
static void band(Rim rim, float h0, float h1, float in, float out, int lod, float shade, float tu, float tv) {
    int nu = lod == PL_MED ? 16 : SEG[lod], base = pb_count();
    static const u8 L[6] = {PL_FULL, PL_FAR, PL_HERO, PL_HERO, PL_FAR, PL_MED};
    int rows = 0;
    for (int j = 0; j < 6; j++) {
        if (L[j] < lod) continue;
        static const float T[6] = {0.05f, 0.0f, 0.25f, 0.75f, 1.0f, 0.95f};
        for (int i = 0; i <= nu; i++) {
            float yaw = ((float)i / nu * 2 - 1) * PI_F, pitch = rim_at(rim, yaw) + lerpf(h0, h1, T[j]);
            bool edge = j == 0 || j == 5;
            float f = edge ? in : out - (j == 1 || j == 4 ? 0.006f : 0);
            pb_uv(skull(yaw, pitch, f), grey(shade * (edge ? 0.6f : j == 1 ? 0.92f : 1)), yaw / TAU_F * tu, T[j] * tv);
        }
        rows++;
    }
    for (int j = 0; j + 1 < rows; j++) pb_rows(base + j * (nu + 1), base + (j + 1) * (nu + 1), nu + 1, false);
    for (int j = 0; j < rows; j++) pb_weld(base + j * (nu + 1), base + j * (nu + 1) + nu);
}

// a ball with its own texture coordinates
static void ball(V3 c, V3 r, int seg, GXColor col, float tex) {
    int nv = seg * 2 / 3 < 3 ? 3 : seg * 2 / 3, base = pb_count();
    for (int j = 0; j <= nv; j++)
        for (int i = 0; i <= seg; i++) {
            float th = PI_F * j / nv, a = TAU_F * i / seg;
            pb_uv(v3(c.x + sinf(th) * sinf(a) * r.x, c.y + cosf(th) * r.y, c.z + sinf(th) * cosf(a) * r.z), color_scale(col, 0.84f + 0.16f * (cosf(th) * 0.5f + 0.5f)),
                  (float)i / seg * tex, (float)j / nv * tex * 0.5f);
        }
    for (int j = 0; j < nv; j++) pb_rows(base + (j + 1) * (seg + 1), base + j * (seg + 1), seg + 1, false);
    for (int j = 0; j <= nv; j++) pb_weld(base + j * (seg + 1), base + j * (seg + 1) + seg);
}

// ------------------------------------------------------------------ hats

static void ball_cap(PartMesh* pm, bool haired, int lod) {
    static const Dome D = {{0.30f, 0.14f, -0.12f}, {0, 0.018f, -0.002f}, {0.138f, 0.156f, 0.150f}};
    pb_begin(NULL);
    dome(&D, haired, lod, lod == PL_HERO ? 12 : lod == PL_FULL ? 7 : lod == PL_MED ? 4 : 3, 0, 0, 6);
    if (lod < PL_FAR) ball(v3(0, D.c.y + D.r.y + 0.001f, D.c.z), v3(0.011f, 0.0055f, 0.011f), SMALL[lod], grey(0.88f), 0);
    // the bill: a curved visor with a thick edge and a shaded underside
    static const int NA[PL_COUNT] = {18, 10, 5, 3}, NT[PL_COUNT] = {5, 2, 1, 1};
    static const float ROOT[PL_COUNT] = {0.012f, 0.026f, 0.075f, 0.105f};   // it starts behind the dome's flat facets
    int na = NA[lod], nt = NT[lod], top = pb_count(), n = nt + 1;
    float low = sit(haired, lod);
    for (int side = 0; side < 2; side++)
        for (int i = 0; i <= na; i++) {
            float x = (float)i / na * 2 - 1, a = x * 0.98f, r = rim_at(D.rim, a);
            V3 p0 = skull(a, r + 0.012f, low - 0.008f), o = v3_norm(v3(p0.x * 0.45f, 0, p0.z));
            float reach = 0.098f * powf(maxf(1 - x * x, 0), 0.62f) + 0.004f;
            for (int j = 0; j <= nt; j++) {
                float t = (float)j / nt;
                // it falls toward the front and curls down at the sides
                V3 p = v3(p0.x + o.x * reach * t, p0.y - 0.17f * reach * t - 0.0105f * x * x * t - 0.10f * reach * t * t, p0.z + o.z * reach * t);
                if (!j) p = skull(a, r + 0.012f, low - ROOT[lod]);
                if (side) p.y -= 0.0065f * (j ? 1 : 0.4f);
                pb_v(p, grey(side ? 0.50f : 0.97f));
            }
        }
    int bot = top + (na + 1) * n;
    for (int i = 0; i < na; i++) {
        pb_rows(top + i * n, top + (i + 1) * n, n, false);
        pb_rows(bot + (i + 1) * n, bot + i * n, n, false);
    }
    int e = pb_count();
    for (int i = 0; i <= na; i++) { pb_copy(top + i * n + nt, 0.88f); pb_copy(bot + i * n + nt, 1.5f); }
    for (int i = 0; i < na; i++) pb_quad(e + i * 2, e + i * 2 + 1, e + i * 2 + 3, e + i * 2 + 2);
    pm->tint = pb_end();
}

static void beanie(PartMesh* pm, bool haired, int lod) {
    static const Dome D = {{0.23f, 0.11f, -0.30f}, {0, 0.026f, -0.010f}, {0.143f, 0.158f, 0.152f}};
    float low = sit(haired, lod);
    pb_begin(NULL);
    dome(&D, haired, lod, lod == PL_HERO ? 11 : lod == PL_FULL ? 6 : lod == PL_MED ? 4 : 3, 5, 2.6f, 0);
    band(D.rim, -0.01f, 0.20f, low - 0.03f, low + 0.055f, lod, 0.90f, 5, 0.8f);
    pm->tint = pb_end();
    pm->tint_tex = HT_KNIT;
    float top = D.c.y + D.r.y;
    pb_begin(NULL);
    ball(v3(0, top + 0.014f, D.c.z), v3(0.027f, 0.025f, 0.027f), SMALL[lod], rgb(242, 239, 232), 0);
    pm->dangle = pb_end();
    pm->pivot = v3(0, top - 0.004f, D.c.z);
    pm->swing = 0.6f;
}

static void sun_hat(PartMesh* pm, bool haired, int lod) {
    static const Rim R = {0.33f, 0.20f, 0.05f};
    // {height over the rim, how far in}: a tall crown with a soft edge and a dished top
    static const float CROWN[8][2] = {{0, 0}, {0.036f, 0.001f}, {0.078f, 0.004f}, {0.112f, 0.010f}, {0.131f, 0.024f}, {0.140f, 0.046f}, {0.139f, 0.072f}, {0.134f, 0.2f}};
    static const u8 CL[8] = {PL_FAR, PL_HERO, PL_HERO, PL_MED, PL_FAR, PL_HERO, PL_FULL, PL_FAR};
    int nu = SEG[lod], base, n = nu + 1, rows = 0;
    float low = sit(haired, lod);
    GXColor straw = rgb(230, 206, 154);
    pb_begin(NULL);
    base = pb_count();
    for (int j = 0; j < 8; j++) {
        if (CL[j] < lod) continue;
        for (int i = 0; i <= nu; i++) {
            float yaw = ((float)i / nu * 2 - 1) * PI_F;
            V3 p = skull(yaw, rim_at(R, yaw), low + 0.01f), d = v3_norm(v3(p.x, 0, p.z));
            float w = sqrtf(p.x * p.x + p.z * p.z), in = minf(CROWN[j][1], w), h = CROWN[j][0];
            // pinched at the front of the crown
            float pinch = 0.012f * smoothstep(0.03f, 0.09f, h) * expf(-powf((fabsf(yaw) - 0.62f) / 0.30f, 2));
            in = minf(in + pinch, w);
            float y = lerpf(p.y, 0.030f, smoothstep(0, 0.09f, h)) + h;
            pb_uv(v3(p.x - d.x * in, y, p.z - d.z * in - 0.006f * h / 0.1f), color_scale(straw, 0.94f + 0.06f * h / 0.1f), yaw / TAU_F * 8, h * 14);
        }
        rows++;
    }
    for (int j = 0; j + 1 < rows; j++) pb_rows(base + j * n, base + (j + 1) * n, n, false);
    for (int j = 0; j < rows; j++) pb_weld(base + j * n, base + j * n + nu);
    // the brim: wide, falling a little, with a slow wave
    int nb = lod == PL_HERO ? 5 : lod == PL_FULL ? 2 : 1, brim = pb_count();
    for (int side = 0; side < 2; side++)
        for (int j = 0; j <= nb; j++)
            for (int i = 0; i <= nu; i++) {
                float yaw = ((float)i / nu * 2 - 1) * PI_F, t = (float)j / nb;
                V3 p = skull(yaw, rim_at(R, yaw), side && !j ? LIP[lod] : low + 0.01f), d = v3_norm(v3(p.x, 0, p.z));
                float w = 0.082f * t;
                p = v3(p.x + d.x * w, p.y - t * t * (0.016f + 0.006f * sinf(yaw * 2 + 0.6f)) - (side ? 0.0045f : 0), p.z + d.z * w);
                pb_uv(p, color_scale(straw, side ? 0.66f : 1.0f), yaw / TAU_F * 10, 1 + t * 1.6f);
            }
    for (int j = 0; j < nb; j++) {
        pb_rows(brim + (j + 1) * n, brim + j * n, n, false);
        pb_rows(brim + (nb + 1 + j) * n, brim + (nb + 2 + j) * n, n, false);
    }
    pb_rows(brim + (2 * nb + 1) * n, brim + nb * n, n, false);
    for (int j = 0; j < 2 * (nb + 1); j++) pb_weld(brim + j * n, brim + j * n + nu);
    pm->fixed = pb_end();
    pm->fixed_tex = HT_STRAW;
    // ribbon in the outfit's colour
    pb_begin(NULL);
    base = pb_count();
    for (int j = 0; j < 4; j++)
        for (int i = 0; i <= nu; i++) {
            float yaw = ((float)i / nu * 2 - 1) * PI_F, h = j < 2 ? 0.002f : 0.027f;
            V3 p = skull(yaw, rim_at(R, yaw), low + 0.01f), d = v3_norm(v3(p.x, 0, p.z));
            float out = j == 0 || j == 3 ? -0.004f : 0.0035f;
            pb_v(v3(p.x + d.x * out, lerpf(p.y, 0.030f, smoothstep(0, 0.09f, h)) + h, p.z + d.z * out), grey(j == 3 ? 0.8f : 1));
        }
    for (int j = 0; j < 3; j++) pb_rows(base + j * n, base + (j + 1) * n, n, false);
    for (int j = 0; j < 4; j++) pb_weld(base + j * n, base + j * n + nu);
    pm->tint = pb_end();
}

static void headband(PartMesh* pm, bool haired, int lod) {
    static const Rim R = {0.315f, 0.165f, 0.015f};   // band_line in pebs_hair.c
    // a band hugs the head: just clear of the facets it lies on
    static const float HAIR[PL_COUNT] = {0.079f, 0.087f, 0.088f, 0.084f}, SKIN[PL_COUNT] = {0.038f, 0.046f, 0.036f, 0.024f};
    float out = 1 + (haired ? HAIR : SKIN)[lod];
    pb_begin(NULL);
    band(R, 0, 0.130f, 0.98f, out, lod, 1, 0, 0);
    pm->tint = pb_end();
    if (lod == PL_FAR) return;
    pb_begin(NULL);
    band(R, 0.048f, 0.082f, out - 0.020f, out + 0.006f, lod < PL_MED ? lod : PL_MED, 0.97f, 0, 0);
    pm->fixed = pb_end();
}

#define BOW_YAW 0.92f
#define BOW_PITCH 0.74f

static void bow(PartMesh* pm, int lod) {
    // two soft loops, a knot, and two short tails
    V3 k = skull(BOW_YAW, BOW_PITCH, 1.0f), up = v3_norm(v3(k.x / HX, k.y / HY, k.z / HZ)), x = v3_norm(v3_cross(v3(0, 0.35f, 1), up)), z = v3_cross(x, up);
    int seg = lod == PL_HERO ? 12 : lod == PL_FULL ? 7 : 5, nn = lod == PL_HERO ? 8 : lod == PL_FULL ? 5 : 3;
    pb_begin(NULL);
    for (int sd = -1; sd <= 1; sd += 2) {
        int base = pb_count();
        for (int j = 0; j <= nn; j++) {
            float t = (float)j / nn, w = 0.006f + 0.021f * sinf(minf(t * 1.35f, 1) * 0.5f * PI_F) * sqrtf(maxf(1 - powf(maxf(t - 0.55f, 0) / 0.45f, 3), 0)) - 0.006f * t;
            V3 c = v3_add(k, v3_add(v3_scale(x, sd * 0.046f * t), v3_scale(up, 0.004f + 0.010f * sinf(t * 2.2f))));
            for (int i = 0; i < seg; i++) {
                float a = TAU_F * i / seg;
                pb_v(v3_add(c, v3_add(v3_scale(z, cosf(a) * w), v3_scale(up, sinf(a) * w * 0.60f))), grey(0.72f + 0.28f * smoothstep(0, 0.5f, t)));
            }
        }
        for (int j = 0; j < nn; j++) {
            if (sd > 0) pb_rows(base + (j + 1) * seg, base + j * seg, seg, true);
            else pb_rows(base + j * seg, base + (j + 1) * seg, seg, true);
        }
        if (lod == PL_FAR) continue;
        int b = pb_count();
        for (int side = 0; side < 2; side++)
            for (int j = 0; j < 2; j++)
                for (int i = 0; i < 2; i++) {
                    V3 p = v3_add(k, v3_add(v3_scale(x, sd * (0.004f + 0.017f * j) + (i ? 1 : -1) * (0.005f + 0.004f * j)), v3_scale(z, (0.006f + 0.032f * j + (i == (sd > 0)) * 0.006f * j))));
                    pb_v(v3_add(p, v3_scale(up, 0.004f - (side ? 0.002f : 0))), grey(side ? 0.6f : 0.88f));
                }
        V3 n = v3_cross(z, x);
        bool flip = v3_dot(n, up) > 0;
        for (int side = 0; side < 2; side++) {
            int q = b + side * 4;
            if ((side == 0) == flip) pb_quad(q, q + 2, q + 3, q + 1);
            else pb_quad(q, q + 1, q + 3, q + 2);
        }
    }
    ball(v3_add(k, v3_scale(up, 0.011f)), v3(0.0115f, 0.0115f, 0.0115f), SMALL[lod], grey(0.84f), 0);
    pm->dangle = pb_end();
    pm->dangle_tinted = true;
    pm->pivot = k;
    pm->swing = 0.35f;
}

static const Rim FLOWER_LINE = {0.70f, 0.50f, 0.32f};

static void flower(V3 c, V3 n, float r, GXColor petal, float turn, int lod) {
    V3 bx = v3_norm(v3_cross(n, v3(0, 1, 0))), by = v3_cross(bx, n);
    int petals = lod == PL_FAR ? 3 : 5;
    for (int k = 0; k < petals; k++) {
        float a = TAU_F * k / petals + turn, w = petals == 5 ? 0.52f : 0.85f;
        #define AT(ang, rad, lift) v3_add(c, v3_add(v3_scale(n, lift), v3_add(v3_scale(bx, cosf(ang) * (rad)), v3_scale(by, sinf(ang) * (rad)))))
        int m = pb_v(AT(a, 0.0f, 0.001f), color_scale(petal, 0.76f)), l = pb_v(AT(a + w, r * 0.80f, r * 0.14f), petal), t = pb_v(AT(a, r * 1.02f, r * 0.24f), petal), q = pb_v(AT(a - w, r * 0.80f, r * 0.14f), petal);
        int hub = pb_v(AT(a, r * 0.55f, r * 0.03f), color_scale(petal, 0.92f));
        pb_tri(m, l, hub); pb_tri(l, t, hub); pb_tri(t, q, hub); pb_tri(q, m, hub);
        if (lod > PL_HERO) continue;
        // seen edge on from behind as well
        int m2 = pb_copy(m, 0.8f), l2 = pb_copy(l, 0.8f), t2 = pb_copy(t, 0.8f), q2 = pb_copy(q, 0.8f);
        pb_quad(m2, q2, t2, l2);
        #undef AT
    }
    ball(v3_add(c, v3_scale(n, r * 0.10f)), v3(r * 0.27f, r * 0.27f, r * 0.27f), lod == PL_HERO ? 7 : 4, rgb(246, 202, 84), 0);
}

static void flower_crown(PartMesh* pm, int lod) {
    static const GXColor PETAL[4] = {{236, 158, 178, 255}, {250, 246, 238, 255}, {242, 206, 122, 255}, {190, 168, 226, 255}};
    static const u8 KIND[12] = {0, 1, 2, 1, 0, 3, 1, 0, 1, 2, 1, 3};
    int n = lod == PL_HERO ? 12 : lod == PL_FULL ? 10 : lod == PL_MED ? 8 : 6;
    pb_begin(NULL);
    // the vine they are woven on
    band(FLOWER_LINE, -0.045f, 0.035f, 0.99f, 1.025f, lod, 1, 0, 0);
    int vine = pb_count();
    for (int i = 0; i < vine; i++) pb_paint(i, rgb(92, 140, 80));
    for (int i = 0; i < n; i++) {
        float yaw = TAU_F * i / n + 0.1f, pitch = rim_at(FLOWER_LINE, yaw) + (i & 1 ? 0.02f : -0.02f), r = KIND[i] == 1 ? 0.021f : 0.027f;
        V3 c = skull(yaw, pitch, 1.045f);
        flower(c, v3_norm(v3(c.x / (HX * HX), c.y / (HY * HY) * 0.6f, c.z / (HZ * HZ))), r * (lod > PL_FULL ? 1.2f : 1), PETAL[KIND[i]], i * 1.3f, lod);
        if (lod > PL_FULL) continue;
        for (int s = -1; s <= 1; s += 2) {
            // leaves either side
            float y1 = yaw + s * 0.21f, y2 = yaw + s * 0.34f;
            int a = pb_v(skull(yaw + s * 0.10f, pitch, 1.035f), rgb(96, 148, 84)), b = pb_v(skull(y1, pitch + 0.075f, 1.045f), rgb(118, 172, 100)),
                d = pb_v(skull(y2, pitch + 0.02f * s, 1.055f), rgb(128, 182, 108)), e = pb_v(skull(y1, pitch - 0.075f, 1.045f), rgb(110, 164, 94));
            if (s > 0) pb_quad(a, e, d, b);
            else pb_quad(a, b, d, e);
        }
    }
    pm->fixed = pb_end();
}

static void headphones(PartMesh* pm, int lod) {
    int na = lod == PL_HERO ? 24 : lod == PL_FULL ? 14 : lod == PL_MED ? 8 : 6, seg = lod == PL_HERO ? 18 : lod == PL_FULL ? 11 : lod == PL_MED ? 7 : 5;
    // the band: a flat strap from cup to cup
    static const float SX[4] = {-0.012f, 0.012f, 0.012f, -0.012f}, SY[4] = {0, 0, 0.0085f, 0.0085f};
    pb_begin(NULL);
    for (int f = 0; f < 4; f++) {
        int base = pb_count();
        for (int i = 0; i <= na; i++) {
            float a = lerpf(-1.62f, 1.62f, (float)i / na), out = 1 + 0.15f * smoothstep(0.9f, 1.5f, fabsf(a));
            for (int k = 0; k < 2; k++) {
                int q = (f + k) % 4;
                pb_v(v3(sinf(a) * (HX * out + 0.004f + SY[q]), cosf(a) * (HY + 0.004f + SY[q]) - 0.012f, SX[q]), rgb(58, 60, 70));
            }
        }
        for (int i = 0; i < na; i++) pb_quad(base + i * 2, base + i * 2 + 2, base + i * 2 + 3, base + i * 2 + 1);
    }
    // cushions against the ears, then the shells
    static const float CU[3][3] = {{0.92f, 0.030f, 0.30f}, {0.97f, 0.040f, 0.36f}, {1.17f, 0.040f, 0.40f}}, SHELL[4][3] = {{1.15f, 0.041f, 0.8f}, {1.18f, 0.045f, 1.0f}, {1.30f, 0.041f, 1.0f}, {1.36f, 0.027f, 0.96f}};
    for (int part = 0; part < 2; part++) {
        for (int sd = -1; sd <= 1; sd += 2) {
            int base = pb_count(), rows = part ? 4 : 3;
            for (int j = 0; j < rows; j++)
                for (int i = 0; i < seg; i++) {
                    const float* q = part ? SHELL[j] : CU[j];
                    float a = TAU_F * i / seg;
                    pb_v(v3(sd * HX * q[0], -0.014f + cosf(a) * q[1] * 1.12f, -0.006f + sinf(a) * q[1]), part ? grey(q[2]) : grey(q[2]));
                }
            for (int j = 0; j + 1 < rows; j++) {
                if (sd > 0) pb_rows(base + j * seg, base + (j + 1) * seg, seg, true);
                else pb_rows(base + (j + 1) * seg, base + j * seg, seg, true);
            }
            if (!part) continue;
            int c = pb_v(v3(sd * HX * 1.375f, -0.014f, -0.006f), grey(0.9f));
            for (int i = 0; i < seg; i++) {
                int i1 = (i + 1) % seg, r0 = base + 3 * seg;
                if (sd > 0) pb_tri(r0 + i, r0 + i1, c);
                else pb_tri(r0 + i1, r0 + i, c);
            }
        }
        if (!part) { pm->fixed = pb_end(); pb_begin(NULL); }
    }
    pm->tint = pb_end();
}

static void party_hat(PartMesh* pm, int lod) {
    static const float LEN = 0.118f, W = 0.054f;
    int seg = lod == PL_HERO ? 24 : lod == PL_FULL ? 13 : lod == PL_MED ? 8 : 6;
    V3 ax = v3_norm(v3(0.16f, 1, -0.05f)), bx = v3_norm(v3_cross(ax, v3(0, 0, 1))), bz = v3_cross(bx, ax), o = v3(0.010f, -0.010f, 0);
    for (int part = 0; part < 2; part++) {
        // the cone, then thin white rings standing off it
        if (part && lod == PL_FAR) break;
        pb_begin(NULL);
        for (int k = 0; k < (part ? 3 : 1); k++) {
            int base = pb_count();
            float t0 = part ? 0.02f + 0.30f * k : -SINK[lod] / LEN, t1 = part ? t0 + 0.055f : 0.985f;
            for (int j = 0; j < 2; j++)
                for (int i = 0; i < seg; i++) {
                    float t = j ? t1 : t0, r = W * (1 - t) + (part ? 0.0014f : 0), a = TAU_F * i / seg;
                    pb_v(v3_add(o, v3_add(v3_scale(ax, t * LEN), v3_add(v3_scale(bx, sinf(a) * r), v3_scale(bz, cosf(a) * r)))), grey(j || part ? 1 : 0.88f));
                }
            pb_rows(base, base + seg, seg, true);
        }
        *(part ? &pm->fixed : &pm->tint) = pb_end();
    }
    V3 tip = v3_add(o, v3_scale(ax, LEN));
    pb_begin(NULL);
    ball(tip, v3(0.0155f, 0.0155f, 0.0155f), SMALL[lod], rgb(246, 206, 96), 0);
    pm->dangle = pb_end();
    pm->pivot = v3_add(tip, v3_scale(ax, -0.012f));
    pm->swing = 0.8f;
}

#define CROWN_R 0.074f

static void crown(PartMesh* pm, int lod) {
    static const GXColor GOLD = {246, 200, 84, 255}, GEM[3] = {{196, 52, 78, 255}, {52, 116, 204, 255}, {48, 158, 112, 255}};
    int seg = lod == PL_HERO ? 40 : lod == PL_FULL ? 20 : 10, base;
    pb_begin(NULL);
    // outside, over the edge, and back down inside. five points, dipping between them
    static const float ROW[6][2] = {{0, 0}, {0.0f, 0.004f}, {0.006f, 0.0045f}, {1, 0.001f}, {1, -0.004f}, {0, -0.004f}};
    base = pb_count();
    for (int j = 0; j < 6; j++)
        for (int i = 0; i < seg; i++) {
            float a = TAU_F * i / seg, pt = fabsf(fmodf(i * 5.0f / seg + 0.5f, 1.0f) - 0.5f) * 2;
            float h = j == 2 ? 0.010f : ROW[j][0] > 0.5f ? 0.024f + 0.030f * powf(1 - pt, 1.3f) : -SINK[lod], r = CROWN_R + ROW[j][1] + 0.10f * h;
            pb_v(v3(sinf(a) * r, h, cosf(a) * r), color_scale(GOLD, j > 3 ? 0.62f : j < 2 ? 0.84f : 1));
        }
    for (int j = 0; j < 5; j++) pb_rows(base + j * seg, base + (j + 1) * seg, seg, true);
    for (int k = 0; k < 5 && lod < PL_FAR; k++) {
        float a = TAU_F * k / 5;
        ball(v3(sinf(a) * (CROWN_R + 0.005f), 0.057f, cosf(a) * (CROWN_R + 0.005f)), v3(0.0062f, 0.0062f, 0.0062f), lod == PL_HERO ? 10 : 4, rgb(255, 230, 150), 0);
        if (lod < PL_MED) {
            float b = a + TAU_F / 10;
            ball(v3(sinf(a) * (CROWN_R + 0.004f), 0.018f, cosf(a) * (CROWN_R + 0.004f)), v3(0.0070f, 0.0080f, 0.0070f), lod == PL_HERO ? 10 : 4, GEM[k % 3], 0);
            if (lod == PL_HERO) ball(v3(sinf(b) * (CROWN_R + 0.004f), 0.012f, cosf(b) * (CROWN_R + 0.004f)), v3(0.0042f, 0.0042f, 0.0042f), 8, rgb(250, 246, 238), 0);
        }
    }
    pm->fixed = pb_end();
}

// ------------------------------------------------------------------ fit
// how the hats that rest on loose hair are placed over each style, worked out once

typedef struct { float bow, flowers, flowers_z, side, over, party, crown; } Fit;
static Fit s_fit[PEB_HAIRS];

// height at which a ring of radius w slips down onto the hair, over the head's centre
static float rest_height(int hair, float w) {
    for (float p = 1.45f; p > 0.3f; p -= 0.02f) {
        float r = 0, y = 0;
        for (int i = 0; i < 6; i++) {
            float yaw = TAU_F * i / 6;
            V3 q = skull(yaw, p, hair_surface(hair, yaw, p));
            r += sqrtf(q.x * q.x + q.z * q.z) / 6;
            y += q.y / 6;
        }
        if (r >= w) return y;
    }
    return HY * 0.8f;
}

static void fit_hats(void) {
    for (int h = 0; h < PEB_HAIRS; h++) {
        Fit* f = &s_fit[h];
        f->bow = hair_surface(h, BOW_YAW, BOW_PITCH);
        f->flowers = 0;
        for (int i = 0; i < 16; i++) f->flowers += hair_surface(h, TAU_F * i / 16, rim_at(FLOWER_LINE, TAU_F * i / 16)) / 16;
        // big hair is deeper behind than in front: slide the wreath back so it touches all round
        f->flowers_z = 0.45f * HZ * (hair_surface(h, 0, rim_at(FLOWER_LINE, 0)) - hair_surface(h, PI_F, rim_at(FLOWER_LINE, PI_F)));
        float side = 1;
        for (float p = -0.3f; p < 1.2f; p += 0.1f) side = maxf(side, hair_surface(h, 0.5f * PI_F, p) * cosf(p));
        f->side = maxf(1, side * 0.985f);
        f->over = hair_surface(h, 0, 0.5f * PI_F) + 0.012f;
        if (h == 20) { f->flowers += 0.085f; f->side += 0.10f; f->over += 0.020f; }   // over the ropes, not among them
        f->party = rest_height(h, 0.040f);
        f->crown = rest_height(h, CROWN_R - 0.004f);
    }
}

void hat_fit(Mtx out, int hat, int hair) {
    const Fit* f = &s_fit[clampi(hair, 0, PEB_HAIRS - 1)];
    switch (hat) {
        case 5: mtx_trs(out, v3(0, 0, 0), 0, v3(f->bow, f->bow, f->bow)); break;
        case 6: mtx_trs(out, v3(0, 0, f->flowers_z), 0, v3(f->flowers, f->flowers, f->flowers)); break;
        case 7: mtx_trs(out, v3(0, 0, 0), 0, v3(f->side, f->over, 1)); break;
        case 8: mtx_trs(out, v3(0, f->party, 0), 0, v3(1, 1, 1)); break;
        case 9: mtx_trs_euler(out, v3(0, f->crown - 0.004f, -0.008f), v3(-0.07f, 0, 0.05f), v3(1, 1, 1)); break;
        default: mtx_identity(out);
    }
}

void build_hat(int hat) {
    if (hat == 1) fit_hats();
    for (int hv = 0; hv < 2; hv++)
        for (int lod = 0; lod < PL_COUNT; lod++) {
            PartMesh* pm = &g_pm.hat[hat][hv][lod];
            // only hats that rest on the head itself have a second fit over flattened hair
            if (hv && hat > 4) { *pm = g_pm.hat[hat][0][lod]; continue; }
            switch (hat) {
                case 1: ball_cap(pm, hv, lod); break;
                case 2: beanie(pm, hv, lod); break;
                case 3: sun_hat(pm, hv, lod); break;
                case 4: headband(pm, hv, lod); break;
                case 5: bow(pm, lod); break;
                case 6: flower_crown(pm, lod); break;
                case 7: headphones(pm, lod); break;
                case 8: party_hat(pm, lod); break;
                case 9: crown(pm, lod); break;
            }
        }
}

// ------------------------------------------------------------------ glasses
// thin frames that follow the face's curve in front of the eyes, arms back to the ears.
// {lens half width, half height, squareness, rim, heavier brow line, dark lenses}
static const float GL[PEB_GLASSES][6] = {
    {0}, {0.168f, 0.146f, 2.1f, 0.0030f, 1.0f, 0}, {0.176f, 0.130f, 3.6f, 0.0034f, 1.25f, 0},
    {0.186f, 0.108f, 3.0f, 0.0026f, 1.0f, 0}, {0.176f, 0.130f, 2.8f, 0.0024f, 2.3f, 0}, {0.186f, 0.146f, 2.5f, 0.0034f, 1.3f, 1}};

static V3 face_pt(float x, float y, float f) { return skull(x / maxf(cosf(y), 0.3f), y, f); }

// a wire along a curve, square in section so it catches light on its top edge. two sides make a
// flat ribbon facing out
static void wire(const V3* p, const float* r, int n, int seg, bool closed, GXColor c) {
    int base = pb_count();
    for (int i = 0; i < n; i++) {
        V3 t = v3_norm(v3_sub(p[i + 1 < n ? i + 1 : closed ? 1 : i], p[i > 0 ? i - 1 : closed ? n - 2 : i])), out = v3_norm(v3(p[i].x / HX, p[i].y / HY, p[i].z / HZ));
        V3 bx = v3_norm(v3_cross(t, out)), by = v3_cross(bx, t);
        for (int k = 0; k < seg; k++) {
            float a = seg == 2 ? PI_F * k : TAU_F * (k + 0.5f) / seg;
            pb_v(v3_add(p[i], v3_add(v3_scale(bx, cosf(a) * r[i]), v3_scale(by, sinf(a) * r[i]))), c);
        }
    }
    for (int i = 0; i + 1 < n; i++) pb_rows(base + (i + 1) * seg, base + i * seg, seg, seg > 2);
}

void build_glasses(int st) {
    static const GXColor FRAME[PEB_GLASSES] = {{0}, {44, 42, 50, 255}, {40, 38, 44, 255}, {92, 94, 104, 255}, {66, 50, 42, 255}, {34, 34, 40, 255}};
    for (int lod = 0; lod < PL_COUNT; lod++) {
        const float* g = GL[st];
        FrEyeMetrics m;
        fr_eye_metrics(0, &m);
        int n = lod == PL_HERO ? 32 : lod == PL_FULL ? 16 : lod == PL_MED ? 8 : 6, seg = lod == PL_HERO ? 6 : lod == PL_FULL ? 3 : 2;
        // thin wire would drop out at a distance
        float thick = lod == PL_FAR ? 2.0f : lod == PL_MED ? 1.5f : lod == PL_FULL ? 1.12f : 1;
        pb_begin(NULL);
        V3 pts[34];
        float rad[34];
        for (int sd = -1; sd <= 1; sd += 2) {
            for (int i = 0; i <= n; i++) {
                float a = TAU_F * i / n, c = cosf(a), s = sinf(a), e = 2.0f / g[2];
                float x = g[0] * (c < 0 ? -powf(-c, e) : powf(c, e)), y = g[1] * (s < 0 ? -powf(-s, e) : powf(s, e));
                pts[i] = face_pt(sd * m.ex + x, m.ey + y - 0.004f, 1.082f);
                rad[i] = g[3] * thick * lerpf(1.0f, g[4], smoothstep(0.1f, 0.6f, s));
            }
            wire(pts, rad, n + 1, seg, true, FRAME[st]);
            if (g[5] > 0) {
                int c0 = pb_v(face_pt(sd * m.ex, m.ey, 1.086f), rgb(56, 60, 72));
                for (int i = 0; i <= n; i++) pb_v(v3_scale(pts[i], 0.999f), i > n / 2 ? rgb(74, 78, 92) : rgb(30, 32, 40));
                for (int i = 0; i < n; i++) pb_tri(c0, c0 + 1 + i, c0 + 2 + i);
            }
            // hinge to ear, resting on top of it
            V3 arm[4];
            float ar[4];
            for (int k = 0; k < 4; k++) {
                float t = k / 3.0f, yaw = sd * lerpf((m.ex + g[0]) / cosf(m.ey) - 0.01f, 1.46f, t);
                arm[k] = skull(yaw, m.ey + 0.04f + 0.025f * sinf(t * 2.2f), lerpf(1.082f, 1.022f, t));
                ar[k] = maxf(g[3], 0.0026f) * thick * 0.95f;
            }
            wire(arm, ar, 4, seg, false, FRAME[st]);
        }
        V3 br[5];
        float brr[5];
        for (int k = 0; k <= 4; k++) {
            float t = k / 4.0f * 2 - 1;
            br[k] = face_pt(t * (m.ex - g[0] + 0.004f), m.ey + 0.022f + 0.024f * (1 - t * t), 1.086f + 0.020f * (1 - t * t));
            brr[k] = maxf(g[3], 0.0028f) * thick;
        }
        wire(br, brr, 5, seg, false, FRAME[st]);
        g_pm.glasses[st][lod] = pb_end();
    }
}

void build_earrings(void) {
    for (int lod = 0; lod < PL_MED; lod++) {
        int seg = lod == PL_HERO ? 12 : 5, nv = lod == PL_HERO ? 8 : 3;
        pb_begin(NULL);
        for (int sd = -1; sd <= 1; sd += 2) {
            V3 o = ear_lobe(sd);
            int base = pb_count();
            for (int j = 0; j <= nv; j++)
                for (int i = 0; i < seg; i++) {
                    float th = PI_F * j / nv, a = TAU_F * i / seg;
                    V3 n = v3(sinf(th) * sinf(a), cosf(th), sinf(th) * cosf(a));
                    // polished silver: a bright sky, a dark horizon, a paler floor
                    float t = n.y * 0.85f + n.x * sd * 0.35f + n.z * 0.2f;
                    float k = lerpf(0.50f, t > 0 ? 1 : 0.70f, smoothstep(0.02f, 0.62f, fabsf(t)));
                    pb_v(v3(o.x + n.x * 0.0046f, o.y + n.y * 0.0052f, o.z + n.z * 0.0052f), color_scale(rgb(238, 242, 252), k));
                }
            for (int j = 0; j < nv; j++) pb_rows(base + (j + 1) * seg, base + j * seg, seg, true);
        }
        g_pm.earrings[lod] = pb_end();
    }
}

// ------------------------------------------------------------------ textures

Texture g_tex_knit, g_tex_straw;

void build_hat_textures(void) {
    enum { N = 64 };
    u8* px = pi_alloc(N * N * 4, 32, "hat texture");
    for (int k = 0; k < 2; k++) {
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++) {
                float v;
                if (k == 0) {   // columns of v-shaped stitches
                    float cx = fmodf(x / 8.0f, 1.0f) * 2 - 1, cy = fmodf(y / 8.0f + 0.55f * fabsf(cx) + 8, 1.0f);
                    v = 130 + 18 * (0.5f - fabsf(cy - 0.5f) * 2) - 16 * powf(fabsf(cx), 6) - 10 * powf(1 - fabsf(cx), 8);
                } else {        // a plain weave of flat straw
                    int cell = ((x / 8) + (y / 8)) & 1;
                    float a = fmodf((cell ? x : y) / 8.0f, 1.0f), b = fmodf((cell ? y : x) / 8.0f, 1.0f);
                    v = 118 + 20 * sinf(a * PI_F) - 16 * powf(fabsf(b * 2 - 1), 5) + (cell ? 5 : 0);
                }
                memset(&px[(y * N + x) * 4], (u8)clampf(v, 0, 255), 4);
            }
        tex_create_mip(k ? &g_tex_straw : &g_tex_knit, N, N, px, GX_TF_I8, true, 4);
    }
    pi_free(px);
}
