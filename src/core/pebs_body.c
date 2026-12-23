// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// peb bodies: every outfit is two skinned meshes (torso with arms, hips with legs and shoes) plus
// a pair of hands. rings around a joint ride a matrix halfway between its two bones, so elbows and
// knees bend as one surface. a vertex colour carries shade in green and the ink choice in red and
// blue: up to four colours per draw (pebs_draw.c sets them)
#include "pebs_internal.h"

enum { INK_CLOTH, INK_SKIN, INK_TRIM, INK_ALT };

static int bb_v(V3 p, int bone, int ink, float sh) {
    return pb_v(p, (GXColor){(ink & 1) ? 255 : 0, (u8)clampf(sh * 255, 0, 255), (ink & 2) ? 255 : 0, (u8)bone});
}

// one ring of a limb: an ellipse across the bone at height y. lod is the coarsest detail level
// that keeps it; cut starts a new surface (a hem's edge, a cuff)
typedef struct { u8 bone, ink, lod, cut; float y, rx, rz, ox, oz, sh; } Ring;

// turn slides the facets round, so a stripe can lie flat in the middle of one
static void loft_turned(const Ring* r, int n, int seg, int lod, float turn) {
    int prev = -1, prev_n = 0;
    for (int j = 0; j < n; j++) {
        if (r[j].lod < lod) continue;
        bool pole = r[j].rx < 1e-4f;
        int m = pole ? 1 : seg, base = pb_count();
        for (int i = 0; i < m; i++) {
            float a = TAU_F * (i + turn) / m;
            bb_v(v3(r[j].ox + r[j].rx * sinf(a), r[j].y, r[j].oz + r[j].rz * cosf(a)), r[j].bone, r[j].ink, r[j].sh);
        }
        if (prev >= 0 && !r[j].cut)
            for (int i = 0; i < seg; i++) {
                int i1 = (i + 1) % seg;
                int a = prev + (prev_n > 1 ? i : 0), b = prev + (prev_n > 1 ? i1 : 0);
                int c = base + (m > 1 ? i1 : 0), d = base + (m > 1 ? i : 0);
                pb_quad(a, b, c, d);
            }
        prev = base;
        prev_n = m;
    }
}

static void loft(const Ring* r, int n, int seg, int lod) { loft_turned(r, n, seg, lod, 0); }

// a stripe down a limb's side (dir +1 or -1 in x), on the facet a turned loft centres there
static float side_turn(int dir, int seg) { return seg * (dir > 0 ? 0.25f : 0.75f) - 0.5f; }
static void side_stripe(const Ring* r, int n, int seg, int lod, int dir, float half, int ink) {
    float facet = PI_F / seg;
    int prev = -1;
    for (int j = 0; j < n; j++) {
        if (r[j].lod < lod) continue;
        int b = pb_count();
        for (int k = -1; k <= 1; k += 2) {
            float x = cosf(facet) * r[j].rx + 0.0007f, z = tanf(minf(half, facet * 0.9f)) * cosf(facet) * r[j].rz;
            bb_v(v3(r[j].ox + dir * x, r[j].y, r[j].oz - dir * k * z), r[j].bone, ink, r[j].sh);
        }
        if (prev >= 0) pb_quad(prev, prev + 1, b + 1, b);
        prev = b;
    }
}

// ------------------------------------------------------------------ torso
// heights are fractions of the hip to shoulder length, half widths peb units. the shoulder line
// runs tangent to the round of the sleeve, so no notch opens where they meet

typedef struct { float y, wx, wz, zo; u8 lod; } TRow;
static const TRow TORSO[] = {
    {-0.10f, 0.1165f, 0.0885f, -0.0035f, PL_FAR}, {0.08f, 0.1150f, 0.0850f, 0.000f, PL_FULL}, {0.30f, 0.1145f, 0.0840f, 0.004f, PL_HERO},
    {0.46f, 0.1190f, 0.0865f, 0.007f, PL_MED}, {0.72f, 0.1335f, 0.0888f, 0.008f, PL_FULL}, {0.84f, 0.1400f, 0.0860f, 0.006f, PL_HERO},
    {0.95f, 0.1475f, 0.0780f, 0.003f, PL_FAR}, {1.035f, 0.1520f, 0.0660f, 0.000f, PL_FULL}, {1.090f, 0.1340f, 0.0575f, -0.002f, PL_MED},
    {1.135f, 0.1010f, 0.0520f, -0.004f, PL_HERO}, {1.165f, 0.0780f, 0.0495f, -0.005f, PL_HERO}, {1.190f, 0.0590f, 0.0480f, -0.006f, PL_FAR},
};
#define TROWS ARRAY_LEN(TORSO)
#define TL LIMB_TORSO_LEN

static float spow(float x, float e) { return x < 0 ? -powf(-x, e) : powf(x, e); }

static TRow trow(float y) {
    int i = 0;
    while (i < TROWS - 2 && TORSO[i + 1].y < y) i++;
    const TRow *a = &TORSO[i], *b = &TORSO[i + 1];
    float t = clampf((y - a->y) / (b->y - a->y), -0.6f, 1);
    return (TRow){y, lerpf(a->wx, b->wx, t), lerpf(a->wz, b->wz, t), lerpf(a->zo, b->zo, t), 0};
}

// a point on the torso: phi 0 = front, toward +x. grow pushes a layer outward. the neckline dips
// at the throat
static V3 torso_at(float phi, float y, float grow, float dip) {
    TRow r = trow(y);
    float top = smoothstep(0.98f, 1.19f, y), e = lerpf(0.84f, 1.0f, top);
    float s = sinf(phi), c = cosf(phi);
    float yy = y - dip * top * top * smoothstep(-0.4f, 1.0f, c) + 0.012f * top * smoothstep(0.2f, -1.0f, c);
    return v3((r.wx + grow) * spow(s, e), yy * TL, (r.wz + grow) * spow(c, e) + r.zo);
}

// soft occlusion under the arms and the chin, a hint of drape above the hem
static float torso_shade(float phi, float y) {
    float side = fabsf(sinf(phi));
    float k = 1.0f - 0.16f * smoothstep(0.7f, 1.0f, side) * smoothstep(0.95f, 0.72f, y) * smoothstep(0.1f, 0.6f, y);
    return k - 0.12f * smoothstep(1.1f, 1.19f, y);
}

// cloth at the front of the bottom edge follows the thigh under it
static int hem_bone(float phi, float y) {
    return y > 0.1f || cosf(phi) < 0.05f ? BU_TORSO : sinf(phi) < 0 ? BU_HEM_R : BU_HEM_L;
}

// far away there is no collar: the neckline closes on the neck itself
static V3 far_neck(V3 p) { return v3(p.x * 0.66f, p.y + 0.012f, p.z * 0.66f); }

static void torso_shell(int seg, int lod, float grow, float dip, int ink) {
    int prev = -1;
    for (int j = 0; j <= (lod < PL_FAR ? TROWS : TROWS - 1); j++) {
        // one row past the neckline turns in to the neck, in shade
        bool in = j == TROWS;
        if (!in && TORSO[j].lod < lod) continue;
        int b = pb_count();
        for (int i = 0; i < seg; i++) {
            float phi = TAU_F * i / seg, y = in ? 1.19f : TORSO[j].y;
            V3 p = torso_at(phi, y, grow, dip);
            if (in) p = v3(p.x * 0.66f, p.y - 0.010f, p.z * 0.80f);
            if (lod == PL_FAR && j == TROWS - 1) p = far_neck(p);
            bb_v(p, hem_bone(phi, y), ink, in ? 0.42f : torso_shade(phi, y));
        }
        if (prev >= 0) pb_rows(prev, b, seg, true);
        prev = b;
    }
}

// the hem: a ribbed waistband on jackets (band > 0), then a dark lip turning under to the
// trousers. gap leaves the front of an open jacket free
static void torso_hem(int seg, float grow, float band, float gap, float dark) {
    float y0 = TORSO[0].y, low = band > 0 ? y0 - 0.02f : y0, g = grow + (band > 0 ? 0.0018f : 0);
    // {height, layer, shade}
    float row[4][3] = {{y0 + band, grow + 0.0024f, dark}, {low, g, dark * 0.96f}, {low, g, dark * 0.62f}, {low + 0.090f, g - 0.014f, 0.38f}};
    int nu = gap > 0 ? seg + 1 : seg, b = pb_count();
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < nu; i++) {
            float t = (float)i / (gap > 0 ? nu - 1 : nu), phi = gap > 0 ? lerpf(gap, TAU_F - gap, t) : TAU_F * t;
            V3 p = torso_at(phi, row[j][0], row[j][1], 0);
            if (j == 3) p.x *= 0.90f, p.y += 0.010f * fabsf(sinf(phi));   // closes on the outside of a raised thigh
            bb_v(p, hem_bone(phi, row[j][0]), INK_CLOTH, row[j][2]);
        }
    for (int j = band > 0 ? 0 : 2; j < 3; j += 2)
        for (int i = 0; i + (gap > 0 ? 1 : 0) < nu; i++) {
            int i1 = (i + 1) % nu, r0 = b + j * nu, r1 = r0 + nu;
            pb_quad(r0 + i, r1 + i, r1 + i1, r0 + i1);
        }
}

// the angle on the torso at a distance x from its front centre line
static float front_phi(float x, float y) {
    float e = lerpf(0.84f, 1.0f, smoothstep(0.98f, 1.19f, y));
    return asinf(clampf(spow(x / trow(y).wx, 1 / e), -1, 1));
}

// the same point on the flat facets a level draws
static V3 torso_on(float phi, float y, float grow, float dip, int lod) {
    int a = 0, b = 0;
    while (b < TROWS - 1 && (TORSO[b].lod < lod || TORSO[b].y <= y)) { if (TORSO[b].lod >= lod) a = b; b++; }
    float t = clampf((y - TORSO[a].y) / (TORSO[b].y - TORSO[a].y), 0, 1);
    return v3_lerp(torso_at(phi, TORSO[a].y, grow, dip), torso_at(phi, TORSO[b].y, grow, dip), t);
}

// a strip of cloth down the front, w0 to w1 wide either side of the middle, bent where the torso bends
static void front_strip(float w0, float w1, float y0, float y1, float grow, float dip, int nu, int lod, int ink, float sh) {
    int prev = -1;
    for (int j = 0; j <= TROWS; j++) {
        float y = j == 0 ? y0 : j == TROWS ? y1 : TORSO[j].y;
        if (j && j < TROWS && (TORSO[j].lod < lod || y < y0 + 0.02f || y > y1 - 0.02f)) continue;
        int b = pb_count(), wall = lod < PL_MED;   // up close its sides reach down to the cloth
        float w = lerpf(w0, w1, (y - y0) / (y1 - y0));
        for (int i = -wall; i <= nu + wall; i++) {
            float phi = front_phi(clampf((float)i / nu * 2 - 1, -1, 1) * w, y);
            bb_v(torso_on(phi, y, i < 0 || i > nu ? grow - 0.0045f : grow, dip, lod), hem_bone(phi, y), ink, sh * torso_shade(phi, y));
        }
        for (int i = 0; prev >= 0 && i < nu + 2 * wall; i++) pb_quad(prev + i, prev + i + 1, b + i + 1, b + i);
        prev = b;
    }
}

static void button(float phi, float y, float grow, float dip, int seg, int ink, float r) {
    V3 c = torso_at(phi, y, grow, dip);
    int b = bb_v(v3(c.x, c.y, c.z + 0.0022f), BU_TORSO, ink, 1);
    for (int i = 0; i < seg; i++) {
        float a = TAU_F * i / seg;
        bb_v(v3(c.x + sinf(a) * r, c.y + cosf(a) * r, c.z - 0.0005f), BU_TORSO, ink, 0.86f);
    }
    for (int i = 0; i < seg; i++) pb_tri(b, b + 1 + (i + 1) % seg, b + 1 + i);
}

// ------------------------------------------------------------------ collars
// built around the neckline ring. gap leaves the front open by that half angle

static V3 neckline(float phi, float out, float up, float dip) {
    V3 p = torso_at(phi, 1.19f, out, dip);
    p.y += up;
    return p;
}

typedef struct { float out, up; float sh; u8 lod, cut; } CRow;

// rows go from the lower outside edge over the fold and back into the neck. root is the layer of the
// cloth it stands on: up close the lower edge turns under into it
static void collar(const CRow* r, int n, int seg, int lod, float root, float gap, float dip, float point, int ink) {
    int prev = -1, row[8], nr = 0, first = 0;
    while (r[first].lod < lod) first++;
    for (int j = lod < PL_MED ? first - 1 : first; j < n; j++) {
        if (j > first && r[j].lod < lod) continue;
        CRow q = j < first ? (CRow){root - 0.0020f, r[first].up - 0.0015f, r[first].sh * 0.7f, PL_FAR, 0} : r[j];
        int b = pb_count();
        float sink = lod == PL_MED && n > 4 && prev < 0 ? 0.008f : 0;   // a standing collar's foot, under the coarse shoulders
        for (int i = 0; i <= seg; i++) {
            float t = (float)i / seg, phi = gap > 0 ? lerpf(gap, TAU_F - gap, t) : TAU_F * t;
            // the falling edge draws down into a point either side of the opening
            float d = gap > 0 ? minf(phi, TAU_F - phi) - gap : 9;
            float pt = point * smoothstep(0.75f, 0.0f, d) * smoothstep(0.004f, 0.02f, q.out);
            V3 p = neckline(phi, q.out + pt * 0.12f + (lod == PL_MED && j < 2 ? 0.003f : 0), q.up - pt - sink, dip);
            bb_v(p, BU_TORSO, ink, q.sh);
        }
        if (prev >= 0 && !q.cut)
            for (int i = 0; i < seg; i++) pb_quad(prev + i, prev + i + 1, b + i + 1, b + i);
        prev = row[nr++] = b;
    }
    // an open front shows the thickness of the cloth
    for (int k = 1; gap > 0 && k < nr - 1; k++) {
        pb_tri(row[0], row[k], row[k + 1]);
        pb_tri(row[0] + seg, row[k + 1] + seg, row[k] + seg);
    }
}

// an open polo neck: the collar's seam runs down either side of a v from the neck to its apex
#define V_APEX 0.075f
#define V_TOP 0.95f
static float v_seam(float off) { return 1.19f - 0.165f * powf(clampf((V_TOP - off) / (V_TOP - V_APEX), 0, 1), 3); }

// the skin inside the v, sinking into the neck at the top
static void v_skin(int lod) {
    static const float OFF[6] = {V_APEX, 0.14f, 0.22f, 0.36f, 0.56f, V_TOP + 0.03f};
    static const u8 L[6] = {PL_MED, PL_HERO, PL_FULL, PL_HERO, PL_FULL, PL_MED};
    int prev = -1;
    for (int j = 0; j < 6; j++) {
        if (L[j] < lod) continue;
        float y = v_seam(OFF[j]);
        int b = pb_count();
        for (int k = -1; k <= 1; k++)
            bb_v(torso_at(k * (OFF[j] + (j ? 0.03f : 0)), y, lerpf(0.0034f, -0.0115f, smoothstep(1.06f, 1.19f, y)), 0), BU_TORSO, INK_SKIN, 0.92f);
        if (prev >= 0) pb_rows(prev, b, 3, false);
        prev = b;
    }
}

// a folded collar worn open: the leaf falls from the fold and lies on the shoulders and chest,
// longest at its points
static void fold_collar(int seg, int lod, float dip) {
    enum { ROWS = 6 };
    static const u8 L[ROWS] = {PL_MED, PL_HERO, PL_MED, PL_HERO, PL_MED, PL_MED};
    int prev = -1, row[ROWS], nr = 0;
    for (int j = 0; j < ROWS; j++) {
        if (L[j] < lod) continue;
        int b = pb_count();
        for (int i = 0; i <= seg; i++) {
            // columns crowd toward the points
            float t = (float)i / seg * 2 - 1, k = t < 0 ? -1.0f : 1.0f;
            float phi = PI_F + k * (PI_F - V_APEX) * (1 - powf(1 - fabsf(t), 1.7f)), off = minf(phi, TAU_F - phi);
            float y0 = v_seam(off), front = smoothstep(0.85f, 0.15f, off);
            V3 seam = torso_at(phi, y0, 0.001f, 0);
            float rise = 0.0145f * (1 - 0.75f * front), leaf = 0.0225f + 0.012f * smoothstep(0.75f, 0.15f, off);
            V3 p = seam;
            if (j == 0) p = v3(seam.x * 0.90f, minf(seam.y, neckline(phi, 0, 0, dip).y) - 0.004f, seam.z * 0.90f);   // inside the shirt
            else if (j < 3) { p.y += rise * (j == 1 ? 0.75f : 1); p = v3(p.x * (j == 1 ? 0.97f : 1.05f), p.y, p.z * (j == 1 ? 0.97f : 1.05f)); }
            else {
                // walk across the cloth by the leaf's length: square to the seam, straight down at the points and behind
                float want = leaf * (j == 3 ? 0.5f : 1), y = y0, gone = 0;
                float off_cloth = lerpf(0.0030f, lod == PL_MED ? 0.0125f : 0.0060f, smoothstep(V_APEX, 0.5f, off));   // the front edges lie flat
                float slope = (v_seam(off + 0.01f) - v_seam(off - 0.01f)) * 50 * (phi < PI_F ? 1 : -1);
                V3 u = v3_scale(v3_sub(torso_at(phi + 0.02f, y0, 0, 0), torso_at(phi - 0.02f, y0, 0, 0)), 25);
                V3 v = v3_scale(v3_sub(torso_at(phi, y0, 0, 0), torso_at(phi, y0 - 0.02f, 0, 0)), 50);
                float fan = smoothstep(1.3f, 0.7f, off) * smoothstep(V_APEX, 0.22f, off), du = fan * (v3_dot(u, v) + v3_dot(v, v) * slope), dv = -v3_dot(u, u) - v3_dot(u, v) * slope;
                float k1 = 0.004f / v3_len(v3_add(v3_scale(u, du), v3_scale(v, dv)));
                V3 at = torso_at(phi, y, off_cloth, 0);
                while (gone < want && y > 0.8f) {
                    y += dv * k1;
                    phi += du * k1;
                    V3 q = torso_at(phi, y, off_cloth, dip * gone / leaf);
                    gone += v3_dist(q, at);
                    at = q;
                }
                p = at;
                if (j == 3) p.y += 0.0025f * (1 - front);
                if (j == 5) p = torso_at(phi, y, -0.006f, dip);   // meets the shirt
            }
            static const float SH[ROWS] = {0.42f, 0.80f, 0.96f, 0.94f, 0.90f, 0.55f};
            bb_v(p, BU_TORSO, INK_CLOTH, SH[j]);
        }
        if (prev >= 0) pb_rows(b, prev, seg + 1, false);
        prev = row[nr++] = b;
    }
    for (int k = 1; k < nr - 1; k++) {
        pb_tri(row[0], row[k + 1], row[k]);
        pb_tri(row[0] + seg, row[k] + seg, row[k + 1] + seg);
    }
}

// ------------------------------------------------------------------ arms

#define LU LIMB_LEN_UPPER_ARM
#define LF LIMB_LEN_FOREARM
#define LT LIMB_LEN_THIGH
#define LS LIMB_LEN_SHIN

static void short_sleeve(int side, int seg, int lod) {
    int U = BU_ARM_R + side, E = BU_ELBOW_R + side, F = BU_FORE_R + side;
    Ring r[] = {
        {U, 0, PL_FAR, 0, -0.0375f, 0, 0, 0, 0, 0.95f}, {U, 0, PL_HERO, 0, -0.0305f, 0.0215f, 0.0225f, 0, 0, 0.97f},
        {U, 0, PL_MED, 0, -0.0170f, 0.0340f, 0.0356f, 0, 0, 1}, {U, 0, PL_FAR, 0, 0.0120f, 0.0386f, 0.0406f, 0, 0, 1},
        {U, 0, PL_HERO, 0, 0.0520f, 0.0382f, 0.0402f, 0, 0, 1}, {U, 0, PL_FAR, 0, 0.0890f, 0.0390f, 0.0410f, 0, 0, 0.98f},
        {U, 0, PL_MED, 1, 0.0890f, 0.0390f, 0.0410f, 0, 0, 0.70f}, {U, 0, PL_MED, 0, 0.0850f, 0.0270f, 0.0280f, 0, 0, 0.42f},
        {U, INK_SKIN, PL_FAR, 1, 0.0830f, 0.0284f, 0.0296f, 0, 0, 0.72f}, {U, INK_SKIN, PL_HERO, 0, 0.1040f, 0.0278f, 0.0290f, 0, 0, 0.95f},
        {U, INK_SKIN, PL_FULL, 0, 0.1320f, 0.0264f, 0.0276f, 0, 0, 1}, {E, INK_SKIN, PL_FAR, 0, 0, 0.0258f, 0.0270f, 0, 0, 1},
        {F, INK_SKIN, PL_FULL, 0, 0.0230f, 0.0264f, 0.0270f, 0, 0, 1}, {F, INK_SKIN, PL_HERO, 0, 0.0520f, 0.0260f, 0.0266f, 0, 0, 1},
        {F, INK_SKIN, PL_MED, 0, 0.0780f, 0.0236f, 0.0244f, 0, 0, 1}, {F, INK_SKIN, PL_FULL, 0, 0.1270f, 0.0182f, 0.0192f, 0, 0, 1},
        {F, INK_SKIN, PL_FAR, 0, 0.1490f, 0.0116f, 0.0146f, 0, 0, 1},   // ends inside the hand
    };
    if (lod == PL_FAR) r[8].y = 0.0880f, r[8].rx = 0.0390f, r[8].rz = 0.0410f;   // no lip far away: the arm itself closes the sleeve
    loft(r, ARRAY_LEN(r), seg, lod);
}

static void long_sleeve(int side, int seg, int lod, bool stripe) {
    int U = BU_ARM_R + side, E = BU_ELBOW_R + side, F = BU_FORE_R + side;
    Ring r[] = {
        {U, 0, PL_FAR, 0, -0.0380f, 0, 0, 0, 0, 0.95f}, {U, 0, PL_HERO, 0, -0.0310f, 0.0220f, 0.0230f, 0, 0, 0.97f},
        {U, 0, PL_MED, 0, -0.0170f, 0.0346f, 0.0364f, 0, 0, 1}, {U, 0, PL_FAR, 0, 0.0120f, 0.0394f, 0.0414f, 0, 0, 1},
        {U, 0, PL_HERO, 0, 0.0640f, 0.0378f, 0.0398f, 0, 0, 1}, {U, 0, PL_FULL, 0, 0.1260f, 0.0346f, 0.0364f, 0, 0, 0.99f},
        {E, 0, PL_FAR, 0, 0, 0.0338f, 0.0356f, 0, 0, 0.97f}, {F, 0, PL_FULL, 0, 0.0240f, 0.0338f, 0.0348f, 0, 0, 0.99f},
        {F, 0, PL_HERO, 0, 0.0680f, 0.0316f, 0.0324f, 0, 0, 1}, {F, 0, PL_FAR, 0, 0.1140f, 0.0280f, 0.0290f, 0, 0, 0.98f},
    };
    int out = side ? 1 : -1;
    loft_turned(r, ARRAY_LEN(r), seg, lod, stripe ? side_turn(out, seg) : 0);
    // the ribbed cuff, closed around the wrist
    Ring c[] = {
        {F, 0, PL_HERO, 0, 0.1100f, 0.0268f, 0.0278f, 0, 0, 0.66f}, {F, 0, PL_MED, 0, 0.1125f, 0.0290f, 0.0300f, 0, 0, 0.84f},
        {F, 0, PL_MED, 0, 0.1370f, 0.0268f, 0.0280f, 0, 0, 0.84f}, {F, 0, PL_MED, 1, 0.1370f, 0.0268f, 0.0280f, 0, 0, 0.6f},
        {F, 0, PL_MED, 0, 0.1350f, 0.0165f, 0.0175f, 0, 0, 0.35f},
        {F, INK_SKIN, PL_FULL, 1, 0.1320f, 0.0172f, 0.0182f, 0, 0, 0.75f}, {F, INK_SKIN, PL_FULL, 0, 0.1490f, 0.0116f, 0.0146f, 0, 0, 1},
    };
    if (lod == PL_MED) c[4].rx = 0.0112f, c[4].rz = 0.0136f, c[4].y = 0.1400f;   // no wrist inside: close on the hand itself
    loft_turned(c, ARRAY_LEN(c), seg, lod, stripe ? side_turn(out, seg) : 0);
    if (stripe && lod < PL_FAR) side_stripe(r + 2, ARRAY_LEN(r) - 2, seg, lod, out, 0.17f, INK_TRIM);
}

// far away the hand is just the end of the arm
static void far_hand(int side, int seg) {
    int F = BU_FORE_R + side;
    Ring r[] = {{F, INK_SKIN, PL_FAR, 0, 0.1080f, 0.0170f, 0.0180f, 0, 0, 1}, {F, INK_SKIN, PL_FAR, 0, 0.1720f, 0.0200f, 0.0230f, 0, 0, 1},
                {F, INK_SKIN, PL_FAR, 0, 0.2060f, 0, 0, 0, 0, 1}};
    loft(r, ARRAY_LEN(r), seg, PL_FAR);
}

// ------------------------------------------------------------------ upper bodies

static const int SEG_TORSO[PL_COUNT] = {30, 17, 9, 6};
static const int SEG_ARM[PL_COUNT] = {14, 8, 5, 3};
static const int SEG_LEG[PL_COUNT] = {16, 9, 5, 4};
static const int SEG_SHOE[PL_COUNT] = {20, 10, 6, 4};

static void neck(int seg, int lod) {
    // from inside the collar up into the skull. it bends above the collar, not through it
    Ring r[] = {
        {BU_TORSO, INK_SKIN, PL_FAR, 0, 1.03f * TL, 0.0530f, 0.0470f, 0, -0.004f, 0.8f}, {BU_TORSO, INK_SKIN, PL_FULL, 0, 1.165f * TL, 0.0452f, 0.0420f, 0, -0.005f, 0.92f},
        {BU_TORSO, INK_SKIN, PL_MED, 0, 1.25f * TL, 0.0428f, 0.0405f, 0, -0.005f, 0.9f}, {BU_HEAD, INK_SKIN, PL_FAR, 0, -0.098f, 0.0430f, 0.0420f, 0, -0.018f, 0.74f},
    };
    if (lod == PL_FAR) r[0].rx = 0.0450f, r[0].rz = 0.0400f;
    loft(r, ARRAY_LEN(r), seg, lod);
}

static const float DIP[PEB_BODIES] = {0.050f, 0.075f, 0.030f, 0.055f};

// half angle of the open zip jacket's front: its edges hang nearly straight down from the collar
static float jacket_gap(float y) { return front_phi(0.031f + 0.017f * smoothstep(0.0f, 1.0f, y) - 0.009f * smoothstep(1.03f, 1.19f, y), y); }

// the part of the tee an open jacket shows. far away it is a stripe down the front of a closed one
static void tee_front(int lod) {
    int nu = lod == PL_HERO ? 8 : lod == PL_FULL ? 4 : 2, prev = -1;
    for (int j = 0; j < TROWS; j++) {
        if (TORSO[j].lod < lod) continue;
        bool far = lod == PL_FAR;
        float y = j || far ? TORSO[j].y : -0.055f, a = jacket_gap(y) + (far ? 0 : 0.14f);   // never longer than the jacket
        int b = pb_count();
        for (int i = 0; i <= nu; i++) {
            float phi = lerpf(-a, a, (float)i / nu);
            V3 p = torso_at(phi, y, far ? 0.0110f : -0.004f, far ? DIP[3] : 0.050f);
            if (far && j == TROWS - 1) p = v3_add(far_neck(p), v3(0, 0, 0.004f));
            bb_v(p, hem_bone(phi, y), INK_TRIM, torso_shade(phi, y));
        }
        if (prev >= 0) pb_rows(prev, b, nu + 1, false);
        prev = b;
    }
}

static void open_jacket(int seg, int lod, float dip) {
    int prev = -1, nu = seg + 1;
    for (int j = 0; j < TROWS; j++) {
        if (TORSO[j].lod < lod) continue;
        float y = TORSO[j].y, a = jacket_gap(y);
        int b = pb_count();
        for (int i = 0; i <= nu; i++) {
            float phi = lerpf(a, TAU_F - a, (float)i / nu);
            bb_v(torso_at(phi, y, 0.0055f, dip), hem_bone(phi, y), INK_CLOTH, torso_shade(phi, y));
        }
        if (prev >= 0)
            for (int i = 0; i < nu; i++) pb_quad(prev + i, prev + i + 1, b + i + 1, b + i);
        prev = b;
    }
    // zip edges: a metal band on each front, closed at its side and turned in toward the tee
    int rail = lod < PL_MED;
    for (int sd = -1; sd <= 1; sd += 2) {
        prev = -1;
        for (int j = 0; j < TROWS; j++) {
            if (TORSO[j].lod < lod) continue;
            // down to the bottom edge, over the waistband
            float y = j ? TORSO[j].y : -0.12f, a = jacket_gap(y), g = y < 0.1f ? 0.0092f : 0.0070f;
            int b = pb_count();
            int hb = hem_bone(sd * a, y);
            if (rail) bb_v(torso_at(sd * (a + 0.045f), y, 0.0045f, dip), hb, INK_ALT, 0.8f);
            bb_v(torso_at(sd * (a + 0.045f), y, g, dip), hb, INK_ALT, 0.95f);
            bb_v(torso_at(sd * a, y, g, dip), hb, INK_ALT, 0.8f);
            bb_v(torso_at(sd * (a - 0.01f), y, -0.010f, dip), hb, INK_CLOTH, 0.4f);
            if (prev >= 0)
                for (int k = 0; k < 2 + rail; k++) {
                    if (sd > 0) pb_quad(prev + k + 1, prev + k, b + k, b + k + 1);
                    else pb_quad(prev + k, prev + k + 1, b + k + 1, b + k);
                }
            prev = b;
        }
    }
    // a short stand-up collar that opens with the fronts
    static const CRow C[] = {{0.0060f, -0.0060f, 0.86f, PL_HERO, 0}, {0.0085f, -0.0010f, 0.90f, PL_MED, 0}, {0.0105f, 0.0170f, 0.92f, PL_FULL, 0},
                             {0.0070f, 0.0215f, 0.88f, PL_MED, 0}, {0.0030f, 0.0170f, 0.62f, PL_HERO, 0}, {-0.0110f, -0.0080f, 0.36f, PL_MED, 0}};
    collar(C, ARRAY_LEN(C), lod == PL_HERO ? 28 : lod == PL_FULL ? 12 : 7, lod, 0.0055f, jacket_gap(1.19f), dip, 0.010f, INK_CLOTH);
}

static Mesh* upper_body(int body, int lod) {
    static const V3 REST[BU_COUNT] = {{0, 0, 0}, {0, 0.457f, 0.006f}, {0, 0, 0}, {0, 0, 0}, {0, LU, 0}, {0, LU, 0}, {0, LU, 0}, {0, LU, 0}, {0, 0, 0}, {0, 0, 0}};
    int seg = SEG_TORSO[lod], sn = lod == PL_HERO ? 16 : lod == PL_FULL ? 9 : lod == PL_MED ? 6 : 4;
    float dip = DIP[body];
    bool near = lod < PL_MED;
    pb_begin(REST);
    neck(sn, lod);
    for (int s = 0; s < 2; s++) {
        if (body < 2) short_sleeve(s, SEG_ARM[lod], lod);
        else long_sleeve(s, SEG_ARM[lod], lod, body == 2);
        if (lod == PL_FAR) far_hand(s, SEG_ARM[lod]);
    }
    int cs = lod == PL_HERO ? 28 : lod == PL_FULL ? 13 : 7;
    if (body == 3) {
        // the tee, and the open jacket standing off it
        tee_front(lod);
        if (lod < PL_FAR) open_jacket(seg, lod, dip);
        else torso_shell(seg, lod, 0.004f, dip, INK_CLOTH);
        if (lod < PL_FAR) torso_hem(seg + 1, 0.0055f, 0.10f, jacket_gap(-0.1f) + 0.015f, 0.84f);
    } else {
        torso_shell(seg, lod, body == 2 ? 0.003f : 0, dip, INK_CLOTH);
        if (lod < PL_FAR) torso_hem(seg, body == 2 ? 0.003f : 0, body == 2 ? 0.09f : 0, 0, body == 2 ? 0.84f : 1);
    }
    if (body == 0 || body == 3) {
        // crew neck: a rolled rib
        static const CRow R[] = {{0.0105f, -0.0050f, 0.80f, PL_MED, 0}, {0.0090f, 0.0010f, 0.86f, PL_HERO, 0}, {0.0035f, 0.0035f, 0.86f, PL_MED, 0},
                                 {-0.0080f, -0.0030f, 0.5f, PL_FULL, 0}};
        if (lod < PL_FAR) {
            // few sides at medium range: the rib sits deeper so its corners stay inside the jacket's collar
            float off = body < 3 ? 0 : lod == PL_MED ? -0.0095f : -0.004f;
            CRow q[ARRAY_LEN(R)];
            for (int i = 0; i < ARRAY_LEN(R); i++) { q[i] = R[i]; q[i].out += off; if (body == 3) q[i].sh *= 1.08f; }
            collar(q, ARRAY_LEN(R), cs, lod, body == 3 ? -0.004f : 0, 0, body == 3 ? 0.050f : dip, 0, body == 3 ? INK_TRIM : INK_CLOTH);
        }
    }
    if (body == 1 && lod < PL_FAR) {
        // polo: a placket with small buttons, and the collar open on a v of skin above it
        front_strip(0.0115f, 0.0115f, 0.70f, 1.04f, 0.0026f, dip, 1, lod, INK_CLOTH, 0.92f);
        v_skin(lod);
        fold_collar(lod == PL_HERO ? 40 : lod == PL_FULL ? 18 : 8, lod, dip);
        if (near)
            for (int k = 0; k < 2; k++) button(0, 0.79f + k * 0.13f, 0.0036f, dip, lod == PL_HERO ? 9 : 6, INK_TRIM, 0.0046f);
    }
    if (body == 2 && lod < PL_FAR) {
        // track jacket: a stand-up collar zipped to the top, the zip running to the hem
        static const CRow S[] = {{0.0080f, -0.0110f, 0.70f, PL_HERO, 0}, {0.0100f, -0.0060f, 0.90f, PL_MED, 0}, {0.0060f, 0.0230f, 0.90f, PL_FULL, 0},
                                 {0.0030f, 0.0275f, 0.86f, PL_MED, 0}, {-0.0010f, 0.0230f, 0.6f, PL_HERO, 0}, {-0.0050f, -0.0040f, 0.4f, PL_MED, 0}};
        collar(S, ARRAY_LEN(S), cs, lod, 0.003f, 0, dip, 0, INK_CLOTH);
        front_strip(0.0034f, 0.0034f, -0.10f, 1.17f, 0.0066f, dip, 1, lod, INK_TRIM, 1);
        int b = pb_count();
        for (int j = 0; j < 2; j++)
            for (int k = -1; k <= 1; k += 2) bb_v(neckline(k * 0.06f, (j ? 0.0075f : 0.0115f) + (near ? 0 : 0.0030f), j ? 0.0225f : -0.0080f, dip), BU_TORSO, INK_TRIM, 1);
        pb_quad(b, b + 1, b + 3, b + 2);
    }
    return pb_end();
}

// ------------------------------------------------------------------ legs and shoes

// where the sole meets the ground around the foot: rounder at the toe, narrow at the heel
static V3 sole_line(float th, float k) {
    float s = sinf(th), c = cosf(th);
    return v3(spow(s, 0.88f) * (0.0325f + 0.0040f * c) * k, 0, 0.0265f + spow(c, 0.92f) * 0.0690f * (0.5f + 0.5f * k));
}

static void shoe(int side, int lod, float sock) {
    // {in from the sole line toward the ankle opening, height} at the toe and at the heel
    static const float TOE[6][2] = {{0, 0.0160f}, {0.09f, 0.0300f}, {0.36f, 0.0390f}, {0.70f, 0.0490f}, {1, 0.0610f}, {1, 0.0610f}};
    static const float HEEL[6][2] = {{0, 0.0160f}, {0.05f, 0.0320f}, {0.26f, 0.0450f}, {0.62f, 0.0560f}, {1, 0.0650f}, {1, 0.0650f}};
    static const u8 LODS[6] = {15, 3, 5, 3, 15, 7};   // bit = level
    int B = BL_FOOT_R + side, seg = SEG_SHOE[lod];
    float turn = lod == PL_MED ? 0.5f : 0;   // a blunt toe rather than a point
    int prev = -1;
    for (int j = 0; j < 4; j++) {
        // the sole: tread, side wall, and the groove above it
        static const float Y[4] = {0.0f, 0.0040f, 0.0160f, 0.0160f}, K[4] = {0.93f, 1.0f, 1.0f, 0.95f}, SH[4] = {0.72f, 0.94f, 1.0f, 0.7f};
        static const u8 L[4] = {PL_FAR, PL_HERO, PL_FAR, PL_HERO};
        if (L[j] < lod) continue;
        int b = pb_count();
        for (int i = 0; i < seg; i++) {
            float th = TAU_F * (i + turn) / seg;
            V3 p = sole_line(th, K[j]);
            p.y = Y[j] + 0.0045f * powf(maxf(0, cosf(th)), 3);
            bb_v(p, B, INK_ALT, SH[j]);
        }
        if (prev >= 0) pb_rows(prev, b, seg, true);
        else {
            int u = pb_count();
            for (int i = 0; i < seg; i++) pb_copy(b + i, 0.97f);
            for (int i = 1; i < seg - 1; i++) pb_tri(u, u + i + 1, u + i);
        }
        prev = b;
    }
    prev = -1;
    for (int j = 0; j < 6; j++) {
        if (!(LODS[j] >> lod & 1)) continue;
        int b = pb_count();
        bool opening = j == 5;
        for (int i = 0; i < seg; i++) {
            float th = TAU_F * (i + turn) / seg, w = smoothstep(0.1f, 0.9f, cosf(th));
            V3 o = sole_line(th, 0.955f), a = v3(sinf(th) * 0.0235f, 0, -0.006f + cosf(th) * (cosf(th) > 0 ? 0.0270f : 0.0235f));
            float in = lerpf(HEEL[j][0], TOE[j][0], w), y = lerpf(HEEL[j][1], TOE[j][1], w);
            V3 p = v3(lerpf(o.x, a.x, in), y, lerpf(o.z, a.z, in));
            if (j == 0) p.y += 0.0045f * powf(maxf(0, cosf(th)), 3);
            bb_v(p, B, opening ? INK_ALT : INK_TRIM, opening ? sock * 0.85f : j == 0 ? 0.78f : j == 4 ? 0.9f : 1.0f);
        }
        if (prev >= 0 && !opening)
            for (int i = 0; i < seg; i++) pb_quad(prev + i, prev + (i + 1) % seg, b + (i + 1) % seg, b + i);
        prev = b;
    }
    if (lod < PL_FAR) {
        // the ankle fills the opening, so a pitched foot never shows a hole
        int c = bb_v(v3(0, 0.0590f, -0.006f), B, INK_ALT, sock);
        for (int i = 0; i < seg; i++) pb_tri(c, prev + i, prev + (i + 1) % seg);
    }
    if (lod == PL_HERO) {
        // laces
        for (int k = 0; k < 3; k++) {
            // across the instep, on the toe profile
            float z = 0.0440f + 0.0105f * k, in = (sole_line(0, 0.955f).z - z) / (sole_line(0, 0.955f).z - 0.0210f);
            int m = 1;
            while (m < 4 && TOE[m][0] < in) m++;
            float y = lerpf(TOE[m - 1][1], TOE[m][1], (in - TOE[m - 1][0]) / (TOE[m][0] - TOE[m - 1][0]));
            int a = pb_count();
            for (int f = 0; f < 2; f++)
                for (int x = -1; x <= 1; x++) bb_v(v3(x * 0.0130f, y + 0.0014f - x * x * 0.0050f - f * 0.0022f, z + f * 0.0050f), B, INK_ALT, 0.96f);
            pb_quad(a + 3, a + 4, a + 1, a);
            pb_quad(a + 4, a + 5, a + 2, a + 1);
        }
    }
}

static void trousers(int side, int seg, int lod, bool stripe) {
    int T = BL_THIGH_R + side, K = BL_KNEE_R + side, S = BL_SHIN_R + side;
    Ring r[] = {
        {T, 0, PL_FAR, 0, -0.0520f, 0, 0, 0, 0, 0.8f}, {T, 0, PL_HERO, 0, -0.0410f, 0.0310f, 0.0340f, 0, 0, 0.86f},
        {T, 0, PL_FULL, 0, -0.0170f, 0.0462f, 0.0522f, 0, 0, 0.93f}, {T, 0, PL_FAR, 0, 0.0160f, 0.0498f, 0.0562f, 0, 0, 0.97f},
        {T, 0, PL_HERO, 0, 0.0700f, 0.0490f, 0.0532f, 0, 0, 0.98f}, {T, 0, PL_HERO, 0, 0.1200f, 0.0452f, 0.0486f, 0, 0, 1},
        {T, 0, PL_MED, 0, 0.1660f, 0.0424f, 0.0448f, 0, 0, 1}, {K, 0, PL_FULL, 0, 0, 0.0418f, 0.0442f, 0, 0, 0.99f},
        {S, 0, PL_FAR, 0, 0.0270f, 0.0412f, 0.0426f, 0, 0, 1}, {S, 0, PL_HERO, 0, 0.0850f, 0.0384f, 0.0400f, 0, -0.001f, 1},
        {S, 0, PL_HERO, 0, 0.1350f, 0.0368f, 0.0386f, 0, 0, 1}, {S, 0, PL_FAR, 0, 0.1680f, 0.0374f, 0.0402f, 0, 0.002f, 0.97f},
        {S, 0, PL_MED, 1, 0.1680f, 0.0374f, 0.0402f, 0, 0.002f, 0.6f}, {S, 0, PL_MED, 0, 0.1630f, 0.0240f, 0.0260f, 0, 0, 0.3f},
        {S, 0, PL_FULL, 0, 0.1770f, 0.0225f, 0.0250f, 0, 0, 0.4f},
    };
    int out = side ? -1 : 1;
    loft_turned(r, ARRAY_LEN(r), seg, lod, stripe ? side_turn(out, seg) : 0);
    if (stripe && lod < PL_FAR) side_stripe(r + 2, ARRAY_LEN(r) - 5, seg, lod, out, 0.14f, INK_ALT);
}

static void shorts(int side, int seg, int lod) {
    int T = BL_THIGH_R + side, K = BL_KNEE_R + side, S = BL_SHIN_R + side;
    Ring r[] = {
        {T, 0, PL_FAR, 0, -0.0520f, 0, 0, 0, 0, 0.8f}, {T, 0, PL_HERO, 0, -0.0410f, 0.0310f, 0.0340f, 0, 0, 0.86f},
        {T, 0, PL_FULL, 0, -0.0170f, 0.0462f, 0.0525f, 0, 0, 0.93f}, {T, 0, PL_FAR, 0, 0.0160f, 0.0502f, 0.0566f, 0, 0, 0.97f},
        {T, 0, PL_HERO, 0, 0.0800f, 0.0530f, 0.0572f, 0, 0, 1}, {T, 0, PL_FAR, 0, 0.1480f, 0.0552f, 0.0592f, 0, 0, 0.98f},
        {T, 0, PL_MED, 1, 0.1480f, 0.0552f, 0.0592f, 0, 0, 0.62f}, {T, 0, PL_MED, 0, 0.1420f, 0.0390f, 0.0415f, 0, 0, 0.35f},
        {T, INK_SKIN, PL_FULL, 1, 0.1400f, 0.0412f, 0.0436f, 0, 0, 0.7f}, {T, INK_SKIN, PL_HERO, 0, 0.1620f, 0.0400f, 0.0420f, 0, 0, 0.93f},
        {K, INK_SKIN, PL_MED, 0, 0, 0.0386f, 0.0412f, 0, 0.001f, 1}, {S, INK_SKIN, PL_FAR, 0, 0.0280f, 0.0370f, 0.0386f, 0, 0, 1},
        {S, INK_SKIN, PL_FULL, 0, 0.0640f, 0.0378f, 0.0402f, 0, -0.004f, 1}, {S, INK_SKIN, PL_HERO, 0, 0.1080f, 0.0322f, 0.0342f, 0, -0.003f, 1},
        {S, INK_SKIN, PL_FAR, 0, 0.1480f, 0.0252f, 0.0272f, 0, 0, 0.98f}, {S, INK_SKIN, PL_HERO, 0, 0.1720f, 0.0188f, 0.0215f, 0, 0, 0.9f},
        {S, INK_ALT, PL_HERO, 1, 0.1420f, 0.0252f, 0.0272f, 0, 0, 0.8f}, {S, INK_ALT, PL_FAR, 1, 0.1408f, 0.0272f, 0.0294f, 0, 0, 0.97f},
        {S, INK_ALT, PL_FAR, 0, 0.1720f, 0.0205f, 0.0235f, 0, 0, 0.90f},   // narrower than the shoe's opening
    };
    // below full detail the bare knee starts right at the hem
    if (lod > PL_FULL) r[10].cut = 1, r[10].lod = PL_FAR, r[10].bone = (u8)T, r[10].y = 0.1380f, r[7].rx = 0.0365f, r[7].rz = 0.0390f;
    loft(r, ARRAY_LEN(r), seg, lod);
}

static Mesh* lower_body(int body, int lod) {
    static const V3 REST[BL_COUNT] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, LT, 0}, {0, LT, 0}, {0, LT, 0}, {0, LT, 0}, {0, 0, 0}, {0, 0, 0}};
    static const TRow HIPS[] = {{0.32f, 0.1050f, 0.0760f, 0, PL_FAR}, {-0.05f, 0.1085f, 0.0790f, -0.001f, PL_HERO}, {-0.13f, 0.1040f, 0.0770f, -0.003f, PL_MED},
                                {-0.185f, 0.0600f, 0.0600f, -0.003f, PL_FULL}, {-0.225f, 0.0300f, 0.0420f, -0.003f, PL_HERO}};
    int seg = SEG_TORSO[lod] * 2 / 3;
    pb_begin(REST);
    int prev = -1;
    for (int j = 0; j < ARRAY_LEN(HIPS); j++) {
        if (HIPS[j].lod < lod) continue;
        int b = pb_count();
        for (int i = 0; i < seg; i++) {
            float phi = TAU_F * i / seg;
            bb_v(v3(HIPS[j].wx * spow(sinf(phi), 0.9f), HIPS[j].y * TL, HIPS[j].wz * spow(cosf(phi), 0.9f) + HIPS[j].zo), BL_HIPS, INK_CLOTH, j > 2 ? 0.80f : 0.95f);
        }
        if (prev >= 0)
            for (int i = 0; i < seg; i++) pb_quad(prev + i, b + i, b + (i + 1) % seg, prev + (i + 1) % seg);
        prev = b;
    }
    int c = bb_v(v3(0, -0.245f * TL, -0.003f), BL_HIPS, INK_CLOTH, 0.74f);
    for (int i = 0; i < seg; i++) pb_tri(c, prev + (i + 1) % seg, prev + i);
    for (int s = 0; s < 2; s++) {
        if (body == 0) shorts(s, SEG_LEG[lod], lod);
        else trousers(s, SEG_LEG[lod], lod, body == 2);
        shoe(s, lod, body == 0 ? 0.90f : 0.30f);
    }
    return pb_end();
}

// ------------------------------------------------------------------ hands
// fingers toward -y, thumb toward +z, palm toward -sx. three shapes: at rest, a fist, and open.
// tubes have no cap at the start, so they begin inside the palm

static void hand_tube(const V3* p, const float* r, int n, int seg, float squash) {
    int prev = -1;
    for (int j = 0; j <= n; j++) {
        bool tip = j == n;
        int k = tip ? n - 1 : j;
        V3 t = v3_norm(v3_sub(p[k < n - 1 ? k + 1 : k], p[k > 0 ? k - 1 : k]));
        V3 bx = v3_norm(v3_cross(v3(0, 0, 1), t));
        if (v3_len(bx) < 0.5f) bx = v3(1, 0, 0);
        V3 bz = v3_cross(bx, t);
        int b = pb_count();
        if (tip) {
            b = bb_v(v3_add(p[k], v3_scale(t, r[k] * 0.72f)), 0, 0, 1);
            for (int i = 0; i < seg; i++) pb_tri(prev + i, prev + (i + 1) % seg, b);
            return;
        }
        for (int i = 0; i < seg; i++) {
            float a = TAU_F * i / seg;
            bb_v(v3_add(p[k], v3_add(v3_scale(bx, sinf(a) * r[k] * squash), v3_scale(bz, cosf(a) * r[k]))), 0, 0, j ? 1 : 0.9f);
        }
        if (prev >= 0)
            for (int i = 0; i < seg; i++) pb_quad(prev + i, prev + (i + 1) % seg, b + (i + 1) % seg, b + i);
        prev = b;
    }
}

enum { HAND_REST, HAND_FIST, HAND_OPEN, HAND_SHAPES };
typedef struct { float y, hx, hz, cx, cz; u8 lod, finger; } HRow;

// the palm and the fingers held together, with a crease between each two fingers
static void hand_loft(const HRow* r, int n, int seg, int lod, float sx, float tipy) {
    int prev = -1;
    for (int j = 0; j < n; j++) {
        if (r[j].lod < lod) continue;
        int b = pb_count();
        for (int i = 0; i < seg; i++) {
            float a = TAU_F * i / seg, s = spow(sinf(a), 0.7f), c = spow(cosf(a), 0.8f);
            float g = r[j].finger && seg > 11 ? powf(fabsf(cosf(c * TAU_F)), 6) * smoothstep(0.98f, 0.8f, fabsf(c)) : 0;
            // cos(2 pi c) peaks on the creases at -0.5, 0 and 0.5
            float yy = r[j].y + (r[j].finger ? tipy * (c - 0.15f) * (c - 0.15f) : 0);
            bb_v(v3(r[j].hx * s * (1 - 0.16f * g) - sx * r[j].cx, yy, r[j].hz * c + r[j].cz), 0, 0, 1 - 0.2f * g - (j == 0 ? 0.08f : 0));
        }
        if (prev >= 0)
            for (int i = 0; i < seg; i++) pb_quad(prev + i, b + i, b + (i + 1) % seg, prev + (i + 1) % seg);
        prev = b;
    }
    const HRow* e = &r[n - 1];
    int c = bb_v(v3(-sx * (e->cx + 0.001f), e->y - 0.0035f, e->cz), 0, 0, 0.97f);
    for (int i = 0; i < seg; i++) pb_tri(c, prev + (i + 1) % seg, prev + i);
}

static Mesh* build_hand(int shape, int side, int lod) {
    static const V3 REST[1] = {{0, 0, 0}};
    float sx = side ? 1.0f : -1.0f;
    int seg = lod == PL_HERO ? 18 : lod == PL_FULL ? 8 : 5, ts = lod == PL_HERO ? 9 : lod == PL_FULL ? 5 : 3;
    pb_begin(REST);
    if (shape == HAND_FIST) {
        static const HRow R[] = {{0.0040f, 0.0130f, 0.0160f, 0, 0, PL_MED, 0}, {-0.0060f, 0.0150f, 0.0200f, 0, 0, PL_HERO, 0}, {-0.0180f, 0.0180f, 0.0245f, 0.0010f, 0, PL_MED, 0},
                                 {-0.0310f, 0.0190f, 0.0250f, 0.0020f, 0, PL_FULL, 1}, {-0.0420f, 0.0155f, 0.0225f, 0.0030f, 0, PL_MED, 1}};
        hand_loft(R, ARRAY_LEN(R), seg, lod, sx, 0.002f);
        if (lod < PL_FAR) {
            V3 p[4] = {{-sx * 0.0040f, 0.0020f, 0.0082f}, {-sx * 0.0165f, -0.0205f, 0.0205f}, {-sx * 0.0215f, -0.0290f, 0.0120f}, {-sx * 0.0215f, -0.0310f, 0.0020f}};
            float r[4] = {0.0072f, 0.0096f, 0.0082f, 0.0072f};
            if (lod == PL_MED) { p[1] = p[2]; r[1] = r[2]; }
            hand_tube(p, r, lod == PL_MED ? 2 : 4, ts, 1);
        }
    } else if (shape == HAND_OPEN && lod < PL_MED) {
        static const HRow R[] = {{0.0040f, 0.0125f, 0.0155f, 0, 0, PL_FAR, 0}, {-0.0080f, 0.0125f, 0.0195f, 0, 0, PL_HERO, 0}, {-0.0220f, 0.0122f, 0.0240f, 0, 0, PL_FAR, 0},
                                 {-0.0340f, 0.0105f, 0.0235f, 0, 0, PL_FAR, 0}};
        hand_loft(R, ARRAY_LEN(R), seg, lod, sx, 0);
        for (int k = 0; k < 4; k++) {
            float z = 0.0178f - 0.0118f * k, fan = 0.15f - 0.105f * k, len = k == 1 ? 0.036f : k == 3 ? 0.027f : 0.033f, rr = k == 3 ? 0.0060f : 0.0068f;
            V3 p[3];
            float r[3] = {rr * 1.05f, rr, rr * 0.86f};
            for (int m = 0; m < 3; m++) p[m] = v3(-sx * 0.0012f * m, -0.030f - len * m * 0.46f, z + fan * len * m * 0.46f);
            hand_tube(p, r, 3, lod == PL_HERO ? 8 : 4, 0.92f);
        }
        V3 p[3] = {{-sx * 0.0020f, 0.0010f, 0.0078f}, {-sx * 0.0050f, -0.0215f, 0.0305f}, {-sx * 0.0060f, -0.0330f, 0.0400f}};
        float r[3] = {0.0074f, 0.0090f, 0.0072f};
        hand_tube(p, r, 3, ts, 1);
    } else {
        // at rest: the fingers curl in a little
        static const HRow R[] = {{0.0040f, 0.0125f, 0.0155f, 0, 0, PL_MED, 0}, {-0.0060f, 0.0132f, 0.0190f, 0, 0, PL_HERO, 0}, {-0.0180f, 0.0140f, 0.0238f, 0, 0, PL_MED, 0},
                                 {-0.0310f, 0.0134f, 0.0248f, 0.0008f, 0, PL_HERO, 0}, {-0.0430f, 0.0118f, 0.0236f, 0.0040f, 0, PL_FULL, 1}, {-0.0550f, 0.0104f, 0.0214f, 0.0100f, 0, PL_HERO, 1},
                                 {-0.0630f, 0.0078f, 0.0168f, 0.0155f, 0, PL_MED, 1}};
        hand_loft(R, ARRAY_LEN(R), seg, lod, sx, 0.004f);
        if (lod < PL_FAR) {
            V3 p[4] = {{-sx * 0.0020f, 0.0020f, 0.0076f}, {-sx * 0.0080f, -0.0190f, 0.0255f}, {-sx * 0.0115f, -0.0310f, 0.0290f}, {-sx * 0.0140f, -0.0410f, 0.0275f}};
            float r[4] = {0.0072f, 0.0097f, 0.0084f, 0.0070f};
            if (lod == PL_MED) { p[1] = p[2]; r[1] = r[2]; }
            hand_tube(p, r, lod == PL_MED ? 2 : 4, ts, 1);
        }
    }
    Mesh* m = pb_end();
    // hands draw through the pair path, which wants plain shades rather than inks
    for (int i = 0; i < m->nverts; i++) { u8* c = &m->clr[i * 4]; c[0] = c[2] = c[1]; c[3] = 255; }
    DCFlushRange(m->clr, m->nverts * 4);
    return m;
}

// ------------------------------------------------------------------ init

void build_bodies(void) {
    for (int lod = 0; lod < PL_COUNT; lod++) {
        for (int body = 0; body < PEB_BODIES; body++) {
            g_pm.shirt[body][0][lod] = upper_body(body, lod);
            // gold and iridescent cloth are the same cut with their own shading
            g_pm.shirt[body][1][lod] = g_pm.shirt[body][2][lod] = g_pm.shirt[body][0][lod];
            g_pm.legs[body][lod] = lower_body(body, lod);
            skin_compact(g_pm.shirt[body][0][lod]);
            skin_compact(g_pm.legs[body][lod]);
        }
        if (lod == PL_FAR) break;
        static const u8 PAIR[HANDS_COUNT][2] = {{HAND_REST, HAND_REST}, {HAND_FIST, HAND_FIST}, {HAND_OPEN, HAND_OPEN}, {HAND_OPEN, HAND_REST}, {HAND_FIST, HAND_REST}};
        Mesh* hand[HAND_SHAPES][2];
        for (int h = 0; h < HAND_SHAPES; h++)
            for (int s = 0; s < 2; s++) hand[h][s] = build_hand(h, s, lod);
        for (int h = 0; h < HANDS_COUNT; h++) g_pm.hands[h][lod] = pair_build(hand[PAIR[h][0]][0], hand[PAIR[h][1]][1]);
        for (int h = 0; h < HAND_SHAPES; h++)
            for (int s = 0; s < 2; s++) pmesh_free(hand[h][s]);
    }
}
