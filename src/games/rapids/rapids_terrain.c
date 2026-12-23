// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the gorge itself: banks and walls with baked sun and wall shadows, the riverbed, the water
// (a lit body pass and flow-aligned foam that scrolls with the current), cave vaults and the
// waterfall at the head of every course. built once per course in chunks, drawn by visibility
#include "rapids.h"
#include "../../core/mem.h"
#include "../../core/test.h"
#include "../../core/world.h"

#define CHUNK     20
#define MAX_CHUNK (MAX_SAMPLES / CHUNK + 2)
#define WCOLS     15
#define BCOLS     16
#define BEDCOLS   11
#define VCOLS     13

typedef struct {
    Mesh *water[2], *foam[2], *bed, *bank[2], *bank_lo[2], *vault, *lid, *portal;   // water: near and far
    V3 c;
    float r, wr;                     // bounds of the whole chunk with its banks, and of the water alone
    int i0, i1;
    bool cave;
} Chunk;

static Chunk s_ch[MAX_CHUNK];
static int s_nch;
static Mesh *s_head, *s_fall, *s_fall_wide, *s_hills, *s_lagoon, *s_surf;
static V3 s_head_c, s_fall_base, s_lagoon_c;
#define LAGOON_Y 0.04f                       // a hair above the open sea
#define FALL_H 22.5f
static float s_reach[MAX_SAMPLES][2];
static float s_thw[MAX_SAMPLES][TH_COUNT];   // smoothed theme weights
static const float E_COL[BCOLS] = {-1.0f, -0.25f, 0.2f, 0.55f, 1.0f, 1.5f, 2.1f, 2.8f, 3.6f, 4.8f, 7.0f, 10.5f, 16.0f, 24.0f, 40.0f, 70.0f};

Frustum g_fr;
V3 g_sun_to;
GXColor g_sun_col, g_amb_col;

bool fr_visible(V3 c, float r) {
    V3 v = v3_sub(c, g_fr.eye);
    float z = v3_dot(v, g_fr.fwd);
    if (z < -r || z > g_fr.far + r) return false;
    float x = fabsf(v3_dot(v, g_fr.right)), y = fabsf(v3_dot(v, g_fr.up));
    return x < z * g_fr.tan_h + r * 1.5f && y < z * g_fr.tan_v + r * 1.5f;
}

GXColor light_rgb(GXColor b, V3 n, float vis) {
    float nl = maxf(0.0f, -(n.x * g_sun_to.x + n.y * g_sun_to.y + n.z * g_sun_to.z)) * vis;
    // skylight from above and a warm bounce off the gorge for faces turned away from the sky
    float sky = 0.55f + 0.45f * n.y, bounce = 0.22f * (1.0f - saturate(n.y));
    GXColor sk = world_sky_top();
    // a gorge is full of bounced light: shaded rock stays readable, never black
    const float fill = 0.22f * 255.0f * (1.0f - saturate(nl * 1.5f));
    nl *= 0.88f;
    float r = b.r * (fill + g_amb_col.r * sky + sk.r * 0.14f * sky + g_sun_col.r * (nl + bounce * 0.6f)) / 255.0f;
    float g = b.g * (fill + g_amb_col.g * sky + sk.g * 0.14f * sky + g_sun_col.g * (nl + bounce * 0.5f)) / 255.0f;
    float bb = b.b * (fill + g_amb_col.b * sky + sk.b * 0.16f * sky + g_sun_col.b * (nl + bounce * 0.4f)) / 255.0f;
    return rgba((u8)clampf(r, 0, 255), (u8)clampf(g, 0, 255), (u8)clampf(bb, 0, 255), b.a);
}

// lifts the shade and rolls off the highlights, so a face in full sun keeps its colour
static GXColor shoulder(GXColor c, float k) {
    float m = maxf(maxf(c.r, c.g), maxf(c.b, 1)) / 255.0f;
    return color_scale(c, (1.0f - expf(-k * m)) / m);
}
// rock is drawn under a relief and a grain map that take some light away: give it back at the vertices
static GXColor rock_light(GXColor b, V3 n, float vis) { return shoulder(light_rgb(b, n, vis), 1.9f); }

static GXColor mixc(GXColor a, GXColor b, float t) { return color_lerp(a, b, t); }

// foam scatters what light it gets: it stays white in the violet shade of a low sun
GXColor foam_light(float vis) {
    GXColor c = shoulder(light_rgb(rgb(236, 242, 238), v3(0, 1, 0), vis), 3.6f);
    u8 y = (u8)(0.3f * c.r + 0.59f * c.g + 0.11f * c.b);
    return mixc(c, rgb(y, y, y), 0.65f);
}

// thin leaves let the light through: they are lit from every side
GXColor leaf_light(float vis) { return shoulder(light_rgb(WHITE, v3(0, 1, 0), vis), 3.0f); }

// ---------------------------------------------------------------- sun and shape

static float terrain_height(float s, float d) {
    CSample c;
    crs_sample(s, &c);
    float h = crs_wall_height(s, d);
    // the cave roof shades everything under it
    if (c.cave > 0.5f && fabsf(d) < c.hw + 5.0f) h = maxf(h, c.wall[0] + 0.5f);
    return c.y + h;
}

float terrain_sun_vis(V3 p, int* hint) {
    float lx = -g_sun_to.x, ly = -g_sun_to.y, lz = -g_sun_to.z;
    if (ly < 0.04f) return 0.35f;
    int h = hint ? *hint : 0;
    float clear = 9.0f;
    for (float t = 0.9f; t < 40.0f; t += 1.25f + t * 0.06f) {
        float qx = p.x + lx * t, qy = p.y + ly * t, qz = p.z + lz * t;
        float s, d;
        crs_project(qx, qz, &h, &s, &d);
        if (s < -2 || s > g_crs.n * CDS) break;
        float gy = terrain_height(s, d);
        clear = minf(clear, (qy - gy) / (0.35f + t * 0.06f));
        if (clear < -1.0f) break;
    }
    return smoothstep(-1.0f, 1.0f, clear);
}

static void smooth_themes(void) {
    const Course* C = &g_crs;
    static float raw[MAX_SAMPLES][TH_COUNT];
    for (int i = 0; i < C->n; i++)
        for (int t = 0; t < TH_COUNT; t++) raw[i][t] = C->smp[i].theme == t ? 1.0f : 0.0f;
    for (int i = 0; i < C->n; i++)
        for (int t = 0; t < TH_COUNT; t++) {
            float a = 0;
            int n = 0;
            for (int k = -6; k <= 6; k++) {
                int j = clampi(i + k, 0, C->n - 1);
                a += raw[j][t];
                n++;
            }
            s_thw[i][t] = a / n;
        }
    // how far a bank may reach out before it folds over itself on the inside of a bend
    for (int i = 0; i < C->n; i++) {
        float k = 0;
        for (int j = -8; j <= 8; j++) k += C->smp[clampi(i + j, 0, C->n - 1)].curv;
        k /= 17.0f;
        float lim = fabsf(k) > 1e-4f ? 0.85f / fabsf(k) - C->smp[i].hw : 99.0f;
        lim = clampf(lim, 7.0f, 70.0f);
        s_reach[i][0] = k > 0 ? lim : 70.0f;      // left bank is the inside of a left bend
        s_reach[i][1] = k < 0 ? lim : 70.0f;
    }
    for (int pass = 0; pass < 4; pass++)
        for (int i = 1; i < C->n - 1; i++)
            for (int k = 0; k < 2; k++) s_reach[i][k] = minf(s_reach[i][k], (s_reach[i - 1][k] + s_reach[i][k] + s_reach[i + 1][k]) / 3.0f);
}

static float steepness(int i) {
    const float* w = s_thw[i];
    return w[TH_FALLS] + w[TH_CANYON] + w[TH_CAVE] + 0.85f * w[TH_STAIRS] + 0.3f * w[TH_FOREST];
}

static GXColor theme_rock(int th, float y, float n, float m) {
    switch (th) {
        case TH_FALLS: return mixc(mixc(rgb(74, 76, 76), rgb(108, 110, 102), 0.5f + 0.5f * n), rgb(76, 104, 60), saturate(m * 1.4f));
        case TH_CANYON: {
            // layered sandstone: bands follow absolute height so they run the length of the gorge
            float b = sinf(y * 1.25f + n * 0.9f) + 0.5f * sinf(y * 3.1f + m * 2.0f);
            GXColor c = b > 0.6f ? rgb(196, 150, 108) : b > -0.2f ? rgb(170, 108, 74) : b > -0.9f ? rgb(146, 86, 60) : rgb(182, 128, 90);
            return mixc(c, rgb(116, 68, 50), saturate(-n * 0.8f));
        }
        case TH_FOREST: return mixc(mixc(rgb(94, 92, 78), rgb(120, 110, 88), 0.5f + 0.5f * n), rgb(80, 108, 58), saturate(m * 1.2f));
        case TH_CAVE: return mixc(rgb(88, 84, 78), rgb(118, 110, 100), 0.5f + 0.5f * n);
        case TH_STAIRS: {
            float b = 0.5f + 0.5f * sinf(y * 1.6f + n);
            return mixc(mixc(rgb(132, 132, 128), rgb(170, 168, 158), b), rgb(150, 160, 120), saturate(m - 0.2f));
        }
        default: return mixc(rgb(218, 198, 158), rgb(240, 222, 184), 0.5f + 0.5f * n);
    }
}
static GXColor theme_top(int th, float n) {
    switch (th) {
        case TH_CANYON: return mixc(rgb(164, 150, 92), rgb(106, 132, 70), 0.5f + 0.5f * n);
        case TH_ESTUARY: return mixc(rgb(232, 214, 174), rgb(124, 176, 96), saturate(0.3f + n));
        case TH_STAIRS: return mixc(rgb(108, 140, 76), rgb(150, 158, 116), 0.5f + 0.5f * n);
        default: return mixc(rgb(70, 116, 56), rgb(108, 146, 70), 0.5f + 0.5f * n);
    }
}

static GXColor blend_theme(int i, GXColor (*fn)(int, float, float), float a, float b) {
    float r = 0, g = 0, bl = 0;
    for (int t = 0; t < TH_COUNT; t++) {
        float w = s_thw[i][t];
        if (w <= 0) continue;
        GXColor c = fn(t, a, b);
        r += c.r * w; g += c.g * w; bl += c.b * w;
    }
    return rgb((u8)clampf(r, 0, 255), (u8)clampf(g, 0, 255), (u8)clampf(bl, 0, 255));
}
static GXColor top_fn(int t, float a, float b) { (void)a; return theme_top(t, b); }

// one bank vertex: lateral reach and height for sample i, side (0 left), column k
static V3 bank_pos(int i, int side, int k) {
    const CSample* c = &g_crs.smp[i];
    float sg = side == 0 ? 1.0f : -1.0f, s = i * CDS;
    float e = E_COL[k];
    float reach = s_reach[i][side];
    if (e > 4.8f) e = 4.8f + (e - 4.8f) * (reach - 4.8f) / (70.0f - 4.8f);
    float st = steepness(i), w = c->wall[side];
    float n = rn_fbm2(s * 0.19f, E_COL[k] * 0.31f + side * 31.0f, 3, 7);
    float ramp = lerpf(7.0f, 2.8f, st);
    float h;
    if (e < 0) h = e * 0.85f - 0.2f;
    else {
        float t = saturate(e / ramp);
        h = w * (st > 0.55f ? powf(t, 0.7f) : t * t * (3 - 2 * t));
        if (e > ramp) h = w + (e - ramp) * lerpf(0.1f, 0.22f, st);
        // ledges in layered rock: the face steps in and out with height
        float face = saturate(t * 2) * (1 - saturate((e - ramp) * 0.5f));
        h += 0.55f * st * sinf(h * 1.25f + n * 1.6f) * face;
        h += n * 0.8f * st * smoothstep(0.2f, 1.6f, e);
        if (k >= BCOLS - 2) h += (k == BCOLS - 2 ? 9.0f : 24.0f) * (0.6f + 0.5f * rn_noise2(s * 0.02f, side * 7.0f + k, 21)) * lerpf(0.5f, 1.0f, st);
        // the lagoon: dunes fall away to the sea at the far columns
        float est = s_thw[i][TH_ESTUARY];
        if (est > 0 && E_COL[k] >= 7.0f)
            h = lerpf(h, (E_COL[k] < 12.0f ? 0.7f : E_COL[k] < 20.0f ? 0.1f : -1.2f) + 0.35f * rn_noise2(s * 0.06f, side * 5.0f, 23), est);
        // and both spits slip under the water at the river's mouth
        if (g_crs.estuary) h = lerpf(h, -1.3f, smoothstep(g_crs.n - 36.0f, g_crs.n - 10.0f, (float)i));
    }
    // the wall face is never a clean sheet: boulders and buttresses at two scales
    float jit = 0.0f;
    if (e > 0.1f && e < 6.0f) {
        float hn = rn_fbm2(s * 0.55f + side * 13.0f, h * 0.45f, 2, 37);
        jit = (n * 0.6f + hn * 0.55f) * st + hn * 0.25f * (1 - st);
    }
    // a raft leaning on the wall must not sink into its foot
    if (e > -0.5f) jit = maxf(jit, 0.35f * st * (1.0f - smoothstep(0.5f, 2.1f, e)));
    float dd = sg * (c->hw + e + jit);
    return v3(c->x + c->tz * dd, c->y + h, c->z - c->tx * dd);
}

static GXColor bank_color(int i, int side, int k, V3 p, V3 nrm) {
    const CSample* c = &g_crs.smp[i];
    float s = i * CDS, hy = p.y - c->y;
    float n = rn_fbm2(s * 0.13f + side * 9.0f, hy * 0.4f, 3, 11);
    float m = rn_fbm2(s * 0.37f + side * 3.0f, hy * 0.9f, 2, 29);
    float r = 0, g = 0, b = 0;
    for (int t = 0; t < TH_COUNT; t++) {
        float w = s_thw[i][t];
        if (w <= 0) continue;
        GXColor rc = theme_rock(t, p.y, n, m);
        r += rc.r * w; g += rc.g * w; b += rc.b * w;
    }
    GXColor col = rgb((u8)r, (u8)g, (u8)b);
    // dark streaks where water has run down the face for years
    float streak = smoothstep(0.35f, 0.75f, rn_noise2(s * 0.9f + side * 41.0f, hy * 0.08f, 43));
    col = color_scale(col, 1.0f - 0.22f * streak * steepness(i));
    // flat ground grows moss, grass or sand; steep faces stay rock
    float flat = smoothstep(0.5f, 0.8f, nrm.y) * smoothstep(0.5f, 1.6f, hy);
    GXColor top = blend_theme(i, top_fn, 0, n);
    // grass is never one green: darker clumps, sun-dried patches, bare earth on the steeper bits
    float pat = rn_fbm2(s * 0.45f + side * 19.0f, p.x * 0.05f + p.z * 0.05f + hy * 0.3f, 3, 47);
    top = color_scale(top, 0.86f + 0.22f * pat);
    if (pat > 0.35f) top = mixc(top, rgb(150, 150, 96), (pat - 0.35f) * 0.9f);
    top = mixc(top, rgb(112, 92, 66), smoothstep(0.85f, 0.6f, nrm.y) * 0.5f);
    col = mixc(col, top, flat * 0.92f);
    // a wet, darker band where spray and the waterline reach, and a little shade at the foot
    float wet = 1.0f - smoothstep(0.05f, 0.5f + c->rough * 0.9f, hy);
    if (hy < 0) wet = 1;
    col = color_scale(col, (1.0f - 0.45f * wet) * (0.82f + 0.18f * smoothstep(0.0f, 2.5f, hy)));
    if (s_thw[i][TH_FOREST] + s_thw[i][TH_FALLS] > 0.3f && hy < 1.6f && hy > 0.15f && nrm.y > 0.2f)
        col = mixc(col, rgb(64, 92, 48), 0.45f * saturate(s_thw[i][TH_FOREST] + s_thw[i][TH_FALLS]));
    (void)k;
    return col;
}

// ---------------------------------------------------------------- water

static float cave_light(int i, V3 p);

static float foam_at(float s, float d, const Flow* f, const CSample* c) {
    const Course* C = &g_crs;
    float q = d / maxf(c->hw, 1.0f);
    float fm = powf(c->rough, 1.2f) * (0.4f + 0.8f * saturate(1.0f - q * q * 1.3f));
    // lines along the banks
    fm += 0.7f * smoothstep(c->hw - 0.9f, c->hw + 0.2f, fabsf(d)) * (0.5f + c->rough);
    if (c->speed < 2.6f) fm *= 0.4f;
    V3 p = crs_point(s, d);
    if (s < 12.0f) {
        // the plunge pool boils under the falls and settles before the start line
        if (s < 0) p = v3(p.x + c->tx * s, p.y, p.z + c->tz * s);
        float r = v3_dist_xz(p, s_fall_base);
        fm += 1.1f * (1.0f - smoothstep(1.5f, 6.5f, r)) + 0.3f * (1.0f - smoothstep(5.0f, 13.0f, r));
    }
    for (int i = 0; i < C->nrock; i++) {
        const Rock* k = &C->rock[i];
        if (fabsf(k->s - s) > k->r * 4.5f + 3.0f) continue;
        float dx = p.x - k->x, dz = p.z - k->z, dist = sqrtf(dx * dx + dz * dz) - k->r;
        if (dist < 1.3f) fm += 1.1f * (1.0f - dist / 1.3f);
        float al = dx * c->tx + dz * c->tz, la = fabsf(dx * c->tz - dz * c->tx);
        float wake = k->r * 4.5f + 2.5f;
        // two trails of foam peel off the rock's flanks and drift apart downstream
        if (al > 0 && al < wake) {
            float edge = fabsf(la - (k->r * 0.95f + al * 0.18f));
            fm += 0.85f * (1.0f - al / wake) * saturate(1.0f - edge * 1.2f);
        }
    }
    for (int i = 0; i < C->ndrop; i++) {
        const Drop* p2 = &C->drop[i];
        float ds = s - p2->s;
        bool tongue = fabsf(d - p2->tongue_d) < p2->tongue_hw;
        if (ds > -0.1f && ds < 4.5f) fm += (1.2f - ds * 0.22f) * (tongue ? 0.75f : 1.0f);
        if (ds < 0 && ds > -2.5f && tongue) fm *= 0.25f;   // the tongue is glassy
    }
    for (int i = 0; i < C->nwave; i++) {
        const Waves* w = &C->wave[i];
        if (s < w->s0 || s > w->s1) continue;
        float ph = sinf(crs_wave_phase(w, s, q));
        fm += w->amp * 2.2f * maxf(0.0f, ph - 0.3f) * saturate(1.0f - q * q);
    }
    fm += 0.45f * f->eddy * (1.0f - f->eddy) * 4.0f;
    return saturate(fm);
}

typedef struct { float s, y; bool ov; } Row;

// the head wall stands on a circle through the pool; the water runs a little way into it
static float pool_radius(void) { return g_crs.smp[0].hw + 4.4f; }
static float pool_half(float s) { return sqrtf(maxf(pool_radius() * pool_radius() - (1.5f - s) * (1.5f - s), 0.04f)); }

static int water_rows(int i0, int i1, Row* rows) {
    int n = 0;
    if (i0 == 0)
        for (int k = 6; k > 0; k--) rows[n++] = (Row){-(pool_radius() - 1.6f) * k / 6.0f, 0, false};
    for (int i = i0; i <= i1; i++) {
        rows[n++] = (Row){i * CDS, 0, false};
        if (i == i1) break;
        // a wave is three metres long: rows a metre apart would leave it looking like steps
        for (int k = 0; k < g_crs.nwave; k++)
            if (i * CDS >= g_crs.wave[k].s0 && (i + 1) * CDS <= g_crs.wave[k].s1) { rows[n++] = (Row){(i + 0.5f) * CDS, 0, false}; break; }
        for (int k = 0; k < g_crs.ndrop; k++) {
            const Drop* p = &g_crs.drop[k];
            if (p->s > i * CDS && p->s < (i + 1) * CDS) {
                float top = g_crs.smp[i].y, bot = g_crs.smp[i + 1].y;
                static const float F[4] = {0.0f, 0.12f, 0.3f, 0.48f}, Y[4] = {0.0f, 0.12f, 0.55f, 0.94f};
                for (int j = 0; j < 4; j++) rows[n++] = (Row){p->s + F[j], lerpf(top, bot, Y[j]), true};
            }
        }
    }
    return n;
}

typedef struct { V3 p; GXColor col; float u, v; } WVert;

// far away every other row and column will do; the end rows keep all of theirs, so the seams stay shut
static Mesh* water_mesh(WVert vert[][WCOLS], const Row* rows, int nr, bool far) {
    mb_begin(0);
    int a = 0, na = 0;
    for (int r = 0; r < nr; r++) {
        bool thin = far && r > 0 && r < nr - 1;
        if (thin && (r & 1) && !rows[r].ov) continue;
        int b = 0, nb = 0;
        for (int j = 0; j < WCOLS; j += thin ? 2 : 1, nb++) {
            const WVert* w = &vert[r][j];
            int id = mb_vert_uv(w->p, v3(0, 1, 0), w->col, w->u, w->v);
            if (!nb) b = id;
        }
        if (na == nb)
            for (int j = 0; j + 1 < nb; j++) mb_quad((u16)(a + j), (u16)(b + j), (u16)(b + j + 1), (u16)(a + j + 1));
        else if (na) {
            int full = na > nb ? a : b, half = na > nb ? b : a;
            for (int j = 0; j + 1 < WCOLS; j += 2) {
                mb_tri((u16)(full + j), (u16)(half + j / 2), (u16)(full + j + 1));
                mb_tri((u16)(full + j + 1), (u16)(half + j / 2), (u16)(half + j / 2 + 1));
                mb_tri((u16)(full + j + 1), (u16)(half + j / 2 + 1), (u16)(full + j + 2));
            }
        }
        a = b;
        na = nb;
    }
    return mb_end();
}

// no ledge runs dead straight across a river: the rows round a drop bend with its lip
static float lip_bend(float s, float d) {
    float bend = 0;
    for (int i = 0; i < g_crs.ndrop; i++) {
        float near = 1.0f - smoothstep(0.6f, 4.0f, fabsf(s - g_crs.drop[i].s));
        if (near > 0) bend += near * (rn_noise2(d * 0.4f + 40.0f, i * 7.0f, 71) + 0.5f * rn_noise2(d + 40.0f, i * 7.0f, 73) - 0.75f);
    }
    return bend;
}

static void build_water(Chunk* ch) {
    static WVert vert[CHUNK * 2 + 16][WCOLS];
    Row rows[CHUNK * 2 + 16];
    int nr = water_rows(ch->i0, ch->i1, rows);
    for (int pass = 0; pass < 2; pass++) {
        int hint = ch->i0;
        for (int r = 0; r < nr; r++) {
            // the river's last metres thin out over the open lagoon
            float ends = g_crs.estuary ? 1.0f - smoothstep(g_crs.n - 24.0f, g_crs.n - 5.0f, rows[r].s) : 1.0f;
            CSample c;
            crs_sample(rows[r].s, &c);
            float back = minf(rows[r].s, 0.0f), half = rows[r].s <= 0 ? pool_half(rows[r].s) : c.hw + 0.7f;
            for (int j = 0; j < WCOLS; j++) {
                float d = lerpf(-half, half, (float)j / (WCOLS - 1));
                V3 p = crs_point(rows[r].s, d);
                Flow f;
                crs_flow(p.x, p.z, &hint, &f);
                float vis = terrain_sun_vis(p, &hint) * (1.0f - c.cave * 0.85f);
                float along = back + lip_bend(rows[r].s, d);
                p = v3(p.x + c.tx * along, rows[r].ov ? rows[r].y : fabsf(d) > c.hw ? c.y : f.y, p.z + c.tz * along);
                float fm = foam_at(rows[r].s, d, &f, &c);
                if (rows[r].ov) fm = maxf(fm, 0.35f);
                GXColor col;
                if (pass == 0) {
                    float q = d / c.hw, depth = c.depth * (1.0f - 0.8f * q * q);
                    float clear = saturate((3.1f - c.speed) / 1.4f) * (1.0f - c.rough);
                    int si = clampi((int)(rows[r].s / CDS), 0, g_crs.n - 1);
                    float sea = s_thw[si][TH_ESTUARY], wood = s_thw[si][TH_FOREST];
                    GXColor deep = mixc(mixc(rgb(34, 136, 168), rgb(44, 132, 124), wood), rgb(34, 164, 196), sea);
                    GXColor shal = mixc(mixc(rgb(96, 204, 202), rgb(116, 192, 156), wood), rgb(120, 232, 224), sea), aer = rgb(182, 232, 234);
                    col = mixc(shal, deep, saturate(depth / 2.2f));
                    col = mixc(col, aer, saturate(c.rough * 0.35f + fm * 0.15f));
                    // the walls mirrored darkly in the water along the banks
                    float refl = smoothstep(c.hw - 3.5f, c.hw, fabsf(d)) * saturate(c.wall[d > 0 ? 0 : 1] / 8.0f);
                    col = color_scale(col, 1.0f - 0.35f * refl);
                    // sky in the open surface
                    GXColor sky = world_sky_horizon();
                    col = mixc(col, sky, (0.06f + 0.1f * vis) * (1.0f - refl));
                    float a = lerpf(0.93f, 0.55f, clear);
                    if (fabsf(d) > c.hw - 1.0f) a *= 0.8f;
                    a = lerpf(1.0f, a, saturate(rows[r].s / 4.0f));   // too deep to see through under the falls
                    col = shoulder(light_rgb(col, v3(0, 1, 0), 0.3f + 0.7f * vis), 2.1f);
                    // under the mountain the water goes dark, lit only where a shaft comes down
                    if (c.cave > 0.01f) col = color_scale(col, lerpf(1.0f, cave_light(si, p), c.cave));
                    col.a = (u8)(a * ends * 255);
                } else {
                    col = foam_light(0.35f + 0.65f * vis);
                    if (c.cave > 0.01f) col = color_scale(col, lerpf(1.0f, cave_light((int)(rows[r].s / CDS), p), c.cave));
                    col.a = (u8)(fm * ends * 255);
                }
                vert[r][j] = (WVert){p, col, d * 0.2f, (c.tau + back / 1.4f) * 0.5f};
            }
        }
        for (int far = 0; far < 2; far++) (pass == 0 ? ch->water : ch->foam)[far] = water_mesh(vert, rows, nr, far);
    }
}

// where a beach dips into the lagoon, found from the outside in
static V3 shoreline(int i, int side) {
    V3 out = bank_pos(i, side, BCOLS - 1);
    for (int k = BCOLS - 1; k > 0; k--) {
        V3 p = bank_pos(i, side, k);
        if (p.y >= LAGOON_Y) return p.y - out.y > 1e-3f ? v3_lerp(p, out, (p.y - LAGOON_Y) / (p.y - out.y)) : p;
        out = p;
    }
    return out;
}

// the lagoon: shallows that run out from both beaches and from the river's mouth and melt into the open sea
static void build_lagoon(void) {
    const Course* C = &g_crs;
    if (!C->estuary) return;
    enum { NK = 7, MOUTH = 12, STEP = 4 };
    typedef struct { float out, deep, a, surf; } Ring;
    static const Ring BEACH[NK] = {{-3, 0, 0.6f, 0.5f}, {0, 0, 0.6f, 1}, {2.2f, 0.12f, 0.72f, 0.4f}, {6, 0.35f, 0.88f, 0}, {17, 0.8f, 1, 0}, {46, 1, 1, 0}, {120, 1, 0, 0}},
                      OPEN[NK] = {{-20, 1, 0, 0}, {-9, 1, 1, 0}, {0, 1, 1, 0}, {8, 1, 1, 0}, {20, 1, 1, 0}, {48, 1, 1, 0}, {120, 1, 0, 0}};
    static V3 q[MAX_SAMPLES / 2 + MOUTH], o[MAX_SAMPLES / 2 + MOUTH];
    static float open[MAX_SAMPLES / 2 + MOUTH];
    int nr = 0, last = C->n - 1, first = last;
    while (first > STEP && s_thw[first][TH_ESTUARY] > 0.4f) first -= STEP;
    // one row after another down the left beach, round the mouth, and back up the right one
    for (int i = first; i <= last; i += STEP, nr++) {
        q[nr] = shoreline(i, 0);
        o[nr] = v3(C->smp[i].tz, 0, -C->smp[i].tx);
        open[nr] = 0;
    }
    const CSample* e = &C->smp[last];
    V3 l = shoreline(last, 0), r = shoreline(last, 1);
    for (int k = 1; k < MOUTH; k++, nr++) {
        float t = (float)k / MOUTH, ca = cosf(PI_F * t), sa = sinf(PI_F * t);
        q[nr] = v3_lerp(l, r, t);
        o[nr] = v3(e->tz * ca + e->tx * sa, 0, -e->tx * ca + e->tz * sa);
        open[nr] = smoothstep(0.0f, 0.3f, t) * smoothstep(1.0f, 0.7f, t);
    }
    for (int i = last - (last - first) % STEP; i >= first; i -= STEP, nr++) {
        q[nr] = shoreline(i, 1);
        o[nr] = v3(-C->smp[i].tz, 0, C->smp[i].tx);
        open[nr] = 0;
    }
    GXColor deep = mixc(rgb(34, 164, 196), world_sky_horizon(), 0.14f), shal = rgb(130, 232, 218);
    for (int pass = 0; pass < 2; pass++) {
        int cols = pass ? 4 : NK;   // surf only runs along the sand
        mb_begin(0);
        for (int i = 0; i < nr; i++)
            for (int k = 0; k < cols; k++) {
                const Ring *b = &BEACH[k], *m = &OPEN[k];
                V3 p = v3_add(q[i], v3_scale(o[i], lerpf(b->out, m->out, open[i])));
                float a = lerpf(b->a, m->a, open[i]), surf = lerpf(b->surf, m->surf, open[i]);
                if (pass) a = surf * (0.55f + 0.45f * rn_noise2(p.x * 0.11f, p.z * 0.11f, 67));
                GXColor col = foam_light(1.0f);
                if (!pass) col = shoulder(light_rgb(mixc(shal, deep, lerpf(b->deep, m->deep, open[i])), v3(0, 1, 0), 1.0f), 2.1f);
                col.a = (u8)(saturate(a) * 255);
                mb_vert_uv(v3(p.x, LAGOON_Y, p.z), v3(0, 1, 0), col, p.x * 0.2f, p.z * 0.2f);
            }
        for (int i = 0; i + 1 < nr; i++)
            for (int k = 0; k + 1 < cols; k++) {
                u16 a = (u16)(i * cols + k), b = (u16)(a + cols);
                mb_quad(a, b, (u16)(b + 1), (u16)(a + 1));
            }
        *(pass ? &s_surf : &s_lagoon) = mb_end();
    }
    s_lagoon_c = v3(e->x, 0, e->z);
}

// hazy wooded hills on the skyline: past the edge of the banks there is always more land, never bare sky
static void build_hills(void) {
    enum { N = 60, NV = 4 };
    static const float Y[NV] = {-0.5f, -0.16f, -0.03f, 0}, K[NV] = {0.62f, 0.48f, 0.32f, 0};
    GXColor haze = world_sky_horizon(), wood = light_rgb(rgb(84, 112, 80), v3(0, 1, 0), 0.8f);
    mb_begin(0);
    for (int range = 0; range < 2; range++) {
        int base = 0;
        for (int i = 0; i <= N; i++) {
            float a = i * TAU_F / N, x = sinf(a), z = cosf(a);
            float top = (range ? 0.022f : 0.052f) + (range ? 0.03f : 0.05f) * rn_fbm2(x * 3.1f + 9.0f, z * 3.1f, 3, 131 + range);
            for (int k = 0; k < NV; k++) {
                float R = range ? 300.0f : 330.0f, ridge = range ? 0.42f : 0.26f;
                int id = mb_vert(v3(x * R, R * (k == NV - 1 ? maxf(top, 0.004f) : Y[k]), z * R), v3(0, 1, 0), mixc(haze, wood, k == NV - 1 ? ridge : K[k]));
                if (!i && !k) base = id;
            }
        }
        for (int i = 0; i < N; i++)
            for (int k = range ? 0 : NV - 2; k + 1 < NV; k++) {
                u16 a = (u16)(base + i * NV + k), b = (u16)(a + NV);
                mb_quad(a, b, (u16)(b + 1), (u16)(a + 1));
            }
    }
    s_hills = mb_end();
}

static GXColor bed_color(int i) {
    float r = 0, g = 0, b = 0;
    static const GXColor BED[TH_COUNT] = {{92, 90, 84, 255}, {136, 104, 80, 255}, {98, 92, 72, 255}, {62, 60, 58, 255},
                                          {120, 118, 110, 255}, {206, 190, 150, 255}};
    for (int t = 0; t < TH_COUNT; t++) {
        r += BED[t].r * s_thw[i][t]; g += BED[t].g * s_thw[i][t]; b += BED[t].b * s_thw[i][t];
    }
    return rgb((u8)r, (u8)g, (u8)b);
}

static void build_bed(Chunk* ch) {
    mb_begin(0);
    int hint = ch->i0, pool = ch->i0 == 0 ? 3 : 0;   // the first chunk reaches back under the pool to the head wall
    int nr = ch->i1 - ch->i0 + 1 + pool;
    for (int r = 0; r < nr; r++) {
        int i = ch->i0 + (r > pool ? r - pool : 0);
        const CSample* c = &g_crs.smp[i];
        float back = r < pool ? -(pool_radius() - 1.6f) * (pool - r) / pool : 0, hw = back < 0 ? pool_half(back) : c->hw;
        for (int j = 0; j < BEDCOLS; j++) {
            float d = lerpf(-(hw + 1.0f), hw + 1.0f, (float)j / (BEDCOLS - 1));
            float q = d / hw;
            float depth = fabsf(q) < 1 ? c->depth * (1.0f - 0.82f * q * q) : 0.25f;
            V3 p = crs_point(i * CDS, d);
            float along = back + lip_bend(i * CDS, d);   // or a ledge of it stands out of the falling water
            p = v3(p.x + c->tx * along, p.y - depth - 0.05f, p.z + c->tz * along);
            float vis = terrain_sun_vis(v3(p.x, c->y, p.z), &hint) * (1 - c->cave * 0.85f);
            GXColor col = color_scale(bed_color(i), 1.0f - 0.32f * saturate(depth / 2.4f));
            col = rgb((u8)(col.r * 0.78f), (u8)(col.g * 0.9f), (u8)(col.b * 0.88f));
            col = color_scale(light_rgb(col, v3(0, 1, 0), 0.3f + 0.7f * vis), 1.6f);   // the pebble map is dark
            mb_vert_uv(p, v3(0, 1, 0), col, d * 0.55f, (i * CDS + back) * 0.55f);
        }
    }
    for (int r = 0; r + 1 < nr; r++)
        for (int j = 0; j + 1 < BEDCOLS; j++) {
            u16 a = (u16)(r * BEDCOLS + j), b = (u16)(r * BEDCOLS + j + 1), cc = (u16)((r + 1) * BEDCOLS + j + 1), dd = (u16)((r + 1) * BEDCOLS + j);
            mb_quad(a, dd, cc, b);
        }
    ch->bed = mb_end();
}

// ---------------------------------------------------------------- banks

// open shade on a wall is the blue of the sky, and near the river it carries the water's light
static GXColor gorge_light(GXColor c, V3 n, float vis, float hy, float wall) {
    float lit = saturate(-v3_dot(n, g_sun_to) * 1.8f) * vis, sh = (1.0f - lit) * wall;
    float wet = expf(-maxf(hy - 0.4f, 0) * 0.55f) * (1.0f - saturate(n.y)) * wall;
    c = mixc(c, rgb((u8)(c.r * 0.72f), (u8)(c.g * 0.80f), (u8)minf(c.b + 13, 255)), sh * 0.8f);
    c.r = (u8)minf(c.r + lit * wall * 16, 255);
    c.g = (u8)minf(c.g + lit * wall * 9 + wet * 20, 255);
    c.b = (u8)minf(c.b + wet * 26, 255);
    return c;
}

static void build_bank(Chunk* ch, int side) {
    static V3 P[CHUNK + 3][BCOLS];
    static GXColor K[CHUNK + 1][BCOLS];
    int nr = ch->i1 - ch->i0 + 1;
    // one extra row each way for smooth normals across chunk seams
    for (int r = -1; r <= nr; r++) {
        int i = clampi(ch->i0 + r, 0, g_crs.n - 1);
        for (int k = 0; k < BCOLS; k++) P[r + 1][k] = bank_pos(i, side, k);
    }
    mb_begin(0);
    int hint = ch->i0;
    float sg = side == 0 ? 1.0f : -1.0f;
    for (int r = 0; r < nr; r++) {
        int i = ch->i0 + r;
        const CSample* c = &g_crs.smp[i];
        V3 inward = v3(-c->tz * sg, 0, c->tx * sg);
        for (int k = 0; k < BCOLS; k++) {
            V3 p = P[r + 1][k];
            V3 a = P[r + 1][k < BCOLS - 1 ? k + 1 : k], b = P[r + 1][k > 0 ? k - 1 : k];
            V3 fw = P[r + 2][k], bw = P[r][k];
            V3 n = v3_norm(v3_cross(v3_sub(a, b), v3_sub(fw, bw)));
            if (v3_dot(n, v3_add(v3(0, 1.0f, 0), inward)) < 0) n = v3_scale(n, -1);
            float vis = terrain_sun_vis(v3_add(p, v3_scale(n, 0.3f)), &hint);
            K[r][k] = gorge_light(rock_light(bank_color(i, side, k, p, n), n, vis), n, vis, p.y - c->y, steepness(i));
            // alpha is how much of the rock's relief shows: sand lies smooth
            K[r][k].a = (u8)(255 * (1.0f - 0.86f * s_thw[i][TH_ESTUARY]));
            // the texture runs along the river and up the face, so walls keep their grain
            mb_vert_uv(p, n, K[r][k], i * CDS * 0.2f, p.y * 0.2f + E_COL[k] * 0.2f);
        }
    }
    for (int r = 0; r + 1 < nr; r++)
        for (int k = 0; k + 1 < BCOLS; k++) {
            u16 a = (u16)(r * BCOLS + k), b = (u16)(r * BCOLS + k + 1), cc = (u16)((r + 1) * BCOLS + k + 1), dd = (u16)((r + 1) * BCOLS + k);
            V3 pa = P[r + 1][k], pb = P[r + 1][k + 1], pd = P[r + 2][k];
            V3 fn = v3_cross(v3_sub(pb, pa), v3_sub(pd, pa));
            const CSample* c = &g_crs.smp[ch->i0 + r];
            V3 inward = v3(-c->tz * sg, 0, c->tx * sg);
            if (v3_dot(fn, v3_add(v3(0, 1.0f, 0), inward)) >= 0) mb_quad(a, b, cc, dd);
            else mb_quad(a, dd, cc, b);
        }
    ch->bank[side] = mb_end();
    // far version: every other row, half the columns
    static const int KC[7] = {1, 3, 6, 9, 11, 13, 15};
    mb_begin(0);
    int rows[CHUNK + 2], nlr = 0;
    for (int r = 0; r < nr; r += 2) rows[nlr++] = r;
    if (rows[nlr - 1] != nr - 1) rows[nlr++] = nr - 1;
    for (int q = 0; q < nlr; q++) {
        int rr = rows[q], i = ch->i0 + rr;
        for (int k = 0; k < 7; k++) {
            V3 p = P[rr + 1][KC[k]];
            mb_vert_uv(p, v3(0, 1, 0), K[rr][KC[k]], i * CDS * 0.2f, p.y * 0.2f + E_COL[KC[k]] * 0.2f);
        }
    }
    for (int q = 0; q + 1 < nlr; q++)
        for (int k = 0; k + 1 < 7; k++) {
            u16 a = (u16)(q * 7 + k), b = (u16)(q * 7 + k + 1), cc = (u16)((q + 1) * 7 + k + 1), dd = (u16)((q + 1) * 7 + k);
            V3 pa = P[rows[q] + 1][KC[k]], pb = P[rows[q] + 1][KC[k + 1]], pd = P[rows[q + 1] + 1][KC[k]];
            V3 fn = v3_cross(v3_sub(pb, pa), v3_sub(pd, pa));
            const CSample* c = &g_crs.smp[ch->i0 + rows[q]];
            V3 inward = v3(-c->tz * sg, 0, c->tx * sg);
            if (v3_dot(fn, v3_add(v3(0, 1.0f, 0), inward)) >= 0) mb_quad(a, b, cc, dd);
            else mb_quad(a, dd, cc, b);
        }
    // the near version keeps every column: fill what the dropped ones leave open where the two meet
    for (int e = 0; e < 2; e++) {
        int rr = e ? nr - 1 : 0, i = ch->i0 + rr;
        u16 v0 = mb_count();
        for (int k = 0; k < BCOLS; k++) mb_vert_uv(P[rr + 1][k], v3(0, 1, 0), K[rr][k], i * CDS * 0.2f + E_COL[k] * 0.2f, P[rr + 1][k].y * 0.2f);
        for (int q = 0; q + 1 < 7; q++)
            for (int k = KC[q] + 1; k < KC[q + 1]; k++) {
                mb_tri((u16)(v0 + KC[q]), (u16)(v0 + k), (u16)(v0 + k + 1));
                mb_tri((u16)(v0 + KC[q]), (u16)(v0 + k + 1), (u16)(v0 + k));
            }
    }
    ch->bank_lo[side] = mb_end();
}

// ---------------------------------------------------------------- cave

static float cave_light(int i, V3 p) {
    const Course* C = &g_crs;
    float day = 1.0f - g_crs.smp[i].cave;
    float l = 0.16f + 0.84f * day * day;
    for (int k = 0; k < C->nshaft; k++) {
        const Shaft* sh = &C->shaft[k];
        float dx = p.x - sh->x, dz = p.z - sh->z, d2 = dx * dx + dz * dz;
        l += 0.9f * expf(-d2 / (sh->r * sh->r * 2.2f));
    }
    return saturate(l);
}

static void vault_ring(int i, V3* out, float grow) {
    const CSample* c = &g_crs.smp[i];
    float H = 5.6f + 0.7f * rn_noise2(i * 0.11f, 3.0f, 5);
    for (int j = 0; j < VCOLS; j++) {
        float a = PI_F * j / (VCOLS - 1);
        float n = rn_fbm2(i * 0.3f, j * 0.7f, 2, 13) * 0.5f;
        float w = c->hw + 0.6f + grow + n;
        float d = cosf(a) * w;
        float h = (H + grow * 0.6f + n * 0.6f) * powf(maxf(sinf(a), 0), 0.75f) - 0.6f * (1.0f - sinf(a));
        out[j] = v3(c->x + c->tz * d, c->y + h, c->z - c->tx * d);
    }
}

static void build_cave(Chunk* ch) {
    const Course* C = &g_crs;
    int a0 = -1, a1 = -1;
    for (int i = ch->i0; i <= ch->i1; i++)
        if (C->smp[i].cave > 0.5f) { if (a0 < 0) a0 = i; a1 = i; }
    if (a0 < 0) return;
    ch->cave = true;
    int nr = a1 - a0 + 1;
    if (nr >= 2) {
        static V3 R[CHUNK + 2][VCOLS];
        for (int r = 0; r < nr; r++) vault_ring(a0 + r, R[r], 0);
        mb_begin(0);
        for (int r = 0; r < nr; r++) {
            const CSample* c = &C->smp[a0 + r];
            V3 axis = v3(c->x, c->y + 1.5f, c->z);
            for (int j = 0; j < VCOLS; j++) {
                V3 p = R[r][j];
                V3 n = v3_norm(v3_sub(axis, p));
                float l = cave_light(a0 + r, p);
                GXColor col = mixc(rgb(70, 66, 60), rgb(98, 92, 84), 0.5f + 0.5f * rn_noise2(p.x * 0.4f, p.y * 0.5f, 3));
                if (p.y - c->y < 0.5f) col = color_scale(col, 0.7f);
                col = color_scale(col, 1.6f * (0.25f + 0.95f * l));
                mb_vert_uv(p, n, col, j * 0.5f, (a0 + r) * CDS * 0.35f);
            }
        }
        for (int r = 0; r + 1 < nr; r++)
            for (int j = 0; j + 1 < VCOLS; j++) {
                u16 a = (u16)(r * VCOLS + j), b = (u16)(r * VCOLS + j + 1), cc = (u16)((r + 1) * VCOLS + j + 1), dd = (u16)((r + 1) * VCOLS + j);
                V3 fn = v3_cross(v3_sub(R[r][j + 1], R[r][j]), v3_sub(R[r + 1][j], R[r][j]));
                const CSample* c = &C->smp[a0 + r];
                V3 toax = v3_sub(v3(c->x, c->y + 1.5f, c->z), R[r][j]);
                if (v3_dot(fn, toax) >= 0) mb_quad(a, b, cc, dd);
                else mb_quad(a, dd, cc, b);
            }
        ch->vault = mb_end();
        // the rock mass on top, seen from upstream and from above
        mb_begin(0);
        int hint = a0;
        for (int r = 0; r < nr; r++) {
            const CSample* c = &C->smp[a0 + r];
            for (int j = 0; j < 7; j++) {
                float d = lerpf(-(c->hw + 6.5f), c->hw + 6.5f, j / 6.0f);
                float top = maxf(c->wall[0], c->wall[1]) + 0.4f + 0.8f * rn_noise2((a0 + r) * 0.2f, j * 0.9f, 17);
                V3 p = v3(c->x + c->tz * d, c->y + top, c->z - c->tx * d);
                float vis = terrain_sun_vis(v3_add(p, v3(0, 0.3f, 0)), &hint);
                GXColor col = rock_light(mixc(rgb(84, 118, 64), rgb(110, 132, 80), 0.5f + 0.5f * rn_noise2(p.x * 0.3f, p.z * 0.3f, 9)), v3(0, 1, 0), vis);
                mb_vert_uv(p, v3(0, 1, 0), col, d * 0.3f, (a0 + r) * 0.3f);
            }
        }
        for (int r = 0; r + 1 < nr; r++)
            for (int j = 0; j + 1 < 7; j++) {
                u16 a = (u16)(r * 7 + j), b = (u16)(r * 7 + j + 1), cc = (u16)((r + 1) * 7 + j + 1), dd = (u16)((r + 1) * 7 + j);
                mb_quad(a, dd, cc, b);
                mb_quad(a, b, cc, dd);
            }
        ch->lid = mb_end();
    }
    // portals: rock faces around the arch where the river enters and leaves the mountain
    bool in = a0 > 0 && C->smp[a0 - 1].cave <= 0.5f, out = a1 < C->n - 1 && C->smp[a1 + 1].cave <= 0.5f;
    if (!in && !out) return;
    mb_begin(0);
    for (int pk = 0; pk < 2; pk++) {
        if ((pk == 0 && !in) || (pk == 1 && !out)) continue;
        int i = pk == 0 ? a0 : a1;
        const CSample* c = &C->smp[i];
        V3 ring[VCOLS];
        vault_ring(i, ring, 0);
        float top = maxf(c->wall[0], c->wall[1]) + 0.6f, wide = c->hw + 6.5f;
        V3 face_n = pk == 0 ? v3(-c->tx, 0, -c->tz) : v3(c->tx, 0, c->tz);
        int hint = i;
        u16 base = mb_count();
        for (int j = 0; j < VCOLS; j++) {
            float a = PI_F * j / (VCOLS - 1);
            float dx = cosf(a), dy = sinf(a);
            // the outer ring: the arch direction pushed out to the rectangle of rock around it
            float tx = fabsf(dx) > 1e-3f ? wide / fabsf(dx) : 1e9f, ty = dy > 1e-3f ? top / dy : 1e9f;
            float t = minf(tx, ty);
            float d = dx * t, h = dy * t;
            if (j == 0 || j == VCOLS - 1) h = -0.8f;
            V3 o = v3(c->x + c->tz * d, c->y + h, c->z - c->tx * d);
            float vis = terrain_sun_vis(v3_add(ring[j], v3_scale(face_n, 0.4f)), &hint);
            GXColor rc = theme_rock(TH_CAVE, o.y, rn_noise2(j * 0.7f, i * 0.3f, 4), 0);
            mb_vert_uv(ring[j], face_n, rock_light(color_scale(rc, 0.8f), face_n, vis), cosf(a) * c->hw * 0.2f, (ring[j].y - c->y) * 0.2f);
            mb_vert_uv(o, face_n, rock_light(rc, face_n, vis), d * 0.2f, h * 0.2f);
        }
        for (int j = 0; j + 1 < VCOLS; j++) {
            u16 a = (u16)(base + j * 2), b = (u16)(base + j * 2 + 1), cc = (u16)(base + j * 2 + 3), dd = (u16)(base + j * 2 + 2);
            mb_quad(a, b, cc, dd);
            mb_quad(a, dd, cc, b);
        }
    }
    ch->portal = mb_end();
}

// ---------------------------------------------------------------- the falls at the head

static void build_head(void) {
    const Course* C = &g_crs;
    const CSample* c0 = &C->smp[0];
    float R = c0->hw + 2.0f;
    V3 ctr = v3(c0->x + c0->tx * 1.5f, c0->y, c0->z + c0->tz * 1.5f);
    s_head_c = ctr;
    float back = atan2f(-c0->tx, -c0->tz);
    enum { NA = 27, NH = 16 };
    static V3 P[NA][NH];
    for (int a = 0; a < NA; a++) {
        float ang = back + 1.8f * clampf((a - (NA - 1) * 0.5f) / 11.5f, -1.0f, 1.0f);
        // the ends run on behind the banks and sink into the slope, so no sky shows in the corners
        int end = a < NA - 1 - a ? a : NA - 1 - a;
        float out = end == 0 ? 17.0f : end == 1 ? 6.0f : end == 2 ? 1.6f : 0.0f, tall = end == 0 ? 0.6f : end == 1 ? 0.88f : 1.0f;
        float notch = expf(-powf((a - (NA - 1) * 0.5f) / 2.2f, 2.0f));
        for (int h = 0; h < NH; h++) {
            float hy = lerpf(-1.2f, 27.0f, (float)h / (NH - 1));
            float n = rn_fbm2(a * 0.5f, h * 0.45f, 3, 19), m = rn_fbm2(a * 1.3f, h * 1.1f, 2, 23);
            // basalt in steps: ledges every few metres, a recess behind the falling water
            float ledge = 0.55f * sinf(hy * 0.95f + n * 1.8f);
            float rr = R + n * 1.3f + m * 0.45f + ledge + (hy > 21 ? (hy - 21) * 0.9f : 0) - notch * 1.2f * smoothstep(1.0f, 4.0f, hy) + out;
            P[a][h] = v3(ctr.x + sinf(ang) * rr, ctr.y + hy * tall + n * 0.5f, ctr.z + cosf(ang) * rr);
        }
    }
    mb_begin(0);
    int hint = 0;
    for (int a = 0; a < NA; a++)
        for (int h = 0; h < NH; h++) {
            V3 p = P[a][h];
            V3 da = v3_sub(P[a < NA - 1 ? a + 1 : a][h], P[a > 0 ? a - 1 : a][h]);
            V3 dh = v3_sub(P[a][h < NH - 1 ? h + 1 : h], P[a][h > 0 ? h - 1 : h]);
            V3 n = v3_norm(v3_cross(da, dh));
            V3 toc = v3_sub(v3(ctr.x, p.y, ctr.z), p);
            if (v3_dot(n, toc) < 0) n = v3_scale(n, -1);
            float vis = terrain_sun_vis(v3_add(p, v3_scale(n, 0.4f)), &hint);
            float hy = p.y - ctr.y;
            float notch = expf(-powf((a - (NA - 1) * 0.5f) / 2.6f, 2.0f));
            GXColor col = theme_rock(TH_FALLS, p.y, rn_noise2(p.x * 0.3f, p.y * 0.3f, 2), rn_noise2(p.x * 0.7f, p.y * 0.5f, 5));
            // ferns and moss on anything that faces up; the rock behind the spray is dark and wet
            col = mixc(col, mixc(rgb(66, 104, 50), rgb(98, 132, 64), rn_noise2(p.x, p.y, 7) * 0.5f + 0.5f), smoothstep(0.25f, 0.6f, n.y));
            col = color_scale(col, 1.0f - 0.45f * notch - 0.3f * (1.0f - smoothstep(0.0f, 2.0f, hy)));
            if (h >= NH - 2) col = mixc(col, rgb(72, 116, 58), 0.8f);
            mb_vert_uv(p, n, rock_light(col, n, vis), a * 0.55f, hy * 0.22f);
        }
    for (int a = 0; a + 1 < NA; a++)
        for (int h = 0; h + 1 < NH; h++) {
            u16 i0 = (u16)(a * NH + h), i1 = (u16)((a + 1) * NH + h), i2 = (u16)((a + 1) * NH + h + 1), i3 = (u16)(a * NH + h + 1);
            V3 fn = v3_cross(v3_sub(P[a + 1][h], P[a][h]), v3_sub(P[a][h + 1], P[a][h]));
            V3 toc = v3_sub(v3(ctr.x, P[a][h].y, ctr.z), P[a][h]);
            if (v3_dot(fn, toc) >= 0) mb_quad(i0, i1, i2, i3);
            else mb_quad(i0, i3, i2, i1);
        }
    s_head = mb_end();
    // the falling water: a sheet from the notch in the lip down into the pool, thinning out at its sides
    V3 lip = v3(ctr.x + sinf(back) * (R - 2.6f), ctr.y + FALL_H, ctr.z + cosf(back) * (R - 2.6f));
    V3 fw = v3(-sinf(back), 0, -cosf(back)), side = v3(cosf(back), 0, -sinf(back));
    enum { NR = 14, NC = 7 };
    static const float ACROSS[NC] = {-1.0f, -0.74f, -0.38f, 0.0f, 0.38f, 0.74f, 1.0f}, THICK[NC] = {0, 0.6f, 0.95f, 1.0f, 0.95f, 0.6f, 0};
    for (int layer = 0; layer < 2; layer++) {
        mb_begin(0);
        float wid = layer ? 4.0f : 2.7f;
        for (int r = 0; r < NR; r++) {
            float t = r == 0 ? 0 : r == 1 ? 0.04f : (float)(r - 1) / (NR - 2);
            V3 p = v3_add(lip, v3_add(v3_scale(fw, (0.4f * t + 1.6f * t * t) * (layer ? 1.25f : 1.0f)), v3(0, -(FALL_H + 0.5f) * t, 0)));
            float w = wid * (1.0f + 0.5f * t);
            for (int j = 0; j < NC; j++) {
                float a = r == 0 ? 0 : (layer ? 120 : 236) * THICK[j];
                mb_vert_uv(v3_add(p, v3_scale(side, ACROSS[j] * w)), fw, rgba(238, 246, 250, (u8)a), ACROSS[j] * 0.6f + 0.5f, t * 3.0f);
            }
        }
        for (int r = 0; r + 1 < NR; r++)
            for (int j = 0; j + 1 < NC; j++) {
                u16 a = (u16)(r * NC + j), b = (u16)(a + 1), cc = (u16)(a + NC + 1), dd = (u16)(a + NC);
                mb_quad(a, b, cc, dd);
            }
        if (layer) s_fall_wide = mb_end();
        else s_fall = mb_end();
    }
}

void terrain_build(void) {
    const Course* C = &g_crs;
    V3 sd;
    gfx_sun_get(&sd, &g_sun_col, &g_amb_col);
    g_sun_to = v3_norm(sd);
    smooth_themes();
    // where the falls land in the pool: two metres out from the lip, whose wall stands hw + 2 back
    s_fall_base = v3(C->smp[0].x - C->smp[0].tx * (C->smp[0].hw - 4.1f), C->smp[0].y, C->smp[0].z - C->smp[0].tz * (C->smp[0].hw - 4.1f));
    s_nch = 0;
    for (int i0 = 0; i0 < C->n - 1 && s_nch < MAX_CHUNK; i0 += CHUNK) {
        Chunk* ch = &s_ch[s_nch++];
        memset(ch, 0, sizeof *ch);
        ch->i0 = i0;
        ch->i1 = i0 + CHUNK < C->n - 1 ? i0 + CHUNK : C->n - 1;
        build_water(ch);
        build_bed(ch);
        build_bank(ch, 0);
        build_bank(ch, 1);
        build_cave(ch);
        V3 a = v3(C->smp[ch->i0].x, C->smp[ch->i0].y, C->smp[ch->i0].z), b = v3(C->smp[ch->i1].x, C->smp[ch->i1].y, C->smp[ch->i1].z);
        ch->c = v3_lerp(a, b, 0.5f);
        ch->r = v3_dist(a, b) * 0.5f + 24.0f;
        float hw = 0;
        for (int i = ch->i0; i <= ch->i1; i++) hw = maxf(hw, C->smp[i].hw);
        ch->wr = v3_dist(a, b) * 0.5f + hw + 2.0f;
    }
    build_head();
    build_hills();
    build_lagoon();
}

void terrain_free(void) {
    for (int i = 0; i < s_nch; i++) {
        Chunk* ch = &s_ch[i];
        Mesh* ms[] = {ch->water[0], ch->water[1], ch->foam[0], ch->foam[1], ch->bed, ch->bank[0], ch->bank[1], ch->bank_lo[0], ch->bank_lo[1],
                      ch->vault, ch->lid, ch->portal};
        for (int k = 0; k < ARRAY_LEN(ms); k++)
            if (ms[k]) mesh_free(ms[k]);
        memset(ch, 0, sizeof *ch);
    }
    s_nch = 0;
    Mesh** ms[] = {&s_head, &s_fall, &s_fall_wide, &s_hills, &s_lagoon, &s_surf};
    for (int k = 0; k < ARRAY_LEN(ms); k++) {
        if (*ms[k]) mesh_free(*ms[k]);
        *ms[k] = NULL;
    }
}

// ---------------------------------------------------------------- draw

static bool chunk_vis(const Chunk* ch, float far_r) { return fr_visible(ch->c, ch->r + far_r); }
static bool water_vis(const Chunk* ch) { return fr_visible(ch->c, ch->wr); }
// the river is see-through up close and closes over between these distances: no bed beyond them
#define CLEAR_NEAR 26.0f
#define CLEAR_FAR  50.0f
// far enough that its nearest point is well into the haze
static bool chunk_far(const Chunk* ch) { return v3_dist(ch->c, g_fr.eye) - ch->r * 0.6f > 52.0f; }

void terrain_draw_hills(float alpha, bool behind) {
    Mtx m;
    mtx_trs(m, g_fr.eye, 0, v3(1, 1, 1));
    gfx_fog_off();
    gfx_blend(BLEND_ALPHA);
    gfx_backdrop(behind);
    gfx_depth(behind, false);
    gfx_cull(GX_CULL_NONE);
    gfx_draw_unlit(s_hills, m, rgba(255, 255, 255, (u8)(alpha * 255)));
    gfx_cull(GX_CULL_BACK);
    gfx_backdrop(false);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

static void bind_arrays(const Mesh* m) {
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_NRM, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_CLR0, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_TEX0, GX_INDEX16);
    GX_SetArray(GX_VA_POS, m->pos, 12);
    GX_SetArray(GX_VA_NRM, m->nrm, 12);
    GX_SetArray(GX_VA_CLR0, m->clr, 4);
    GX_SetArray(GX_VA_TEX0, m->uv, 8);
}

static void draw_mesh(const Mesh* m, int cost) {
    bind_arrays(m);
    GX_CallDispList(m->dl, m->dl_size);
    gfx_count(m->ntris, 1);
    g_cost[cost] += m->ntris;
}

static void tex_mtx(u32 id, float su, float sv, float ou, float ov) {
    Mtx m = {{su, 0, 0, ou}, {0, sv, 0, fmodf(ov, 1.0f)}, {0, 0, 1, 0}};
    GX_LoadTexMtxImm(m, id, GX_MTX2x4);
}

static void load_identity_model(void) {
    Mtx view;
    gfx_view_mtx(view);
    GX_LoadPosMtxImm(view, GX_PNMTX0);
    GX_LoadNrmMtxImm(view, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);
}

static void baked_light(void) {
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
}

// vertex colour x rock relief x grain; vertex alpha fades the relief into plain pale sand
static void setup_bank(void) {
    load_identity_model();
    baked_light();
    tex_mtx(GX_TEXMTX0, 5.0f, 5.0f, 0.0f, 0.0f);
    GX_SetNumTexGens(2);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0);
    tex_bind(&g_tx_rock, GX_TEXMAP0);
    tex_bind(&g_tx_grain, GX_TEXMAP1);
    GX_SetTevKColor(GX_KCOLOR1, rgb(236, 236, 236));
    GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K1);
    GX_SetNumTevStages(3);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_KONST, GX_CC_TEXC, GX_CC_RASA, GX_CC_ZERO);
    GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_CPREV, GX_CC_RASC, GX_CC_ZERO);
    GX_SetTevOrder(GX_TEVSTAGE2, GX_TEXCOORD1, GX_TEXMAP1, GX_COLORNULL);
    GX_SetTevColorIn(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_CPREV, GX_CC_TEXC, GX_CC_ZERO);
    for (int k = 0; k < 3; k++) {
        u8 st = (u8)(GX_TEVSTAGE0 + k);
        GX_SetTevSwapMode(st, GX_TEV_SWAP0, GX_TEV_SWAP0);
        GX_SetTevColorOp(st, GX_TEV_ADD, GX_TB_ZERO, k == 2 ? GX_CS_SCALE_2 : GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        GX_SetTevKAlphaSel(st, GX_TEV_KASEL_1);
        GX_SetTevAlphaIn(st, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
        GX_SetTevAlphaOp(st, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    }
}

void terrain_draw_opaque(void) {
    Mtx id;
    mtx_identity(id);
    setup_bank();
    for (int i = 0; i < s_nch; i++) {
        const Chunk* ch = &s_ch[i];
        if (!chunk_vis(ch, 34.0f)) continue;
        bool far = chunk_far(ch);
        for (int k = 0; k < 2; k++) draw_mesh(far ? ch->bank_lo[k] : ch->bank[k], COST_BANK);
    }
    for (int i = 0; i < s_nch; i++) {
        const Chunk* ch = &s_ch[i];
        if (!chunk_vis(ch, 0) || chunk_far(ch)) continue;
        if (water_vis(ch) && v3_dist(ch->c, g_fr.eye) - ch->wr < CLEAR_FAR) {
            gfx_draw_tex(ch->bed, id, &g_tx_bed, WHITE, false);
            g_cost[COST_BED] += ch->bed->ntris;
        }
        if (ch->vault) {
            gfx_cull(GX_CULL_NONE);
            gfx_draw_tex2(ch->vault, id, &g_tx_rock, &g_tx_grain, 4.0f, WHITE, false);
            gfx_cull(GX_CULL_BACK);
        }
        if (ch->lid) gfx_draw_tex2(ch->lid, id, &g_tx_rock, &g_tx_grain, 4.0f, WHITE, false);
        if (ch->portal) gfx_draw_tex2(ch->portal, id, &g_tx_rock, &g_tx_grain, 4.0f, WHITE, false);
    }
    if (s_head && fr_visible(s_head_c, 34.0f)) {
        gfx_draw_tex2(s_head, id, &g_tx_rock, &g_tx_grain, 4.0f, WHITE, false);
        g_cost[COST_OTHER] += s_head->ntris;
    }
}

// a texture coordinate that runs 0 to 1 over a range of distance from the eye
static void depth_coord(u16 coord, u32 mtx, float near, float far) {
    float k = 1.0f / (far - near);
    V3 f = v3_scale(g_fr.fwd, k);
    Mtx m = {{f.x, f.y, f.z, -v3_dot(f, g_fr.eye) - near * k}, {0, 0, 0, 0.5f}, {0, 0, 0, 1}};
    GX_LoadTexMtxImm(m, mtx, GX_MTX2x4);
    GX_SetTexCoordGen(coord, GX_TG_MTX2x4, GX_TG_POS, mtx);
}

// body: vertex colour x two ripple layers drifting with the current (mid grey is neutral)
static void setup_body(float t) {
    baked_light();
    tex_mtx(GX_TEXMTX0, 1.0f, 1.0f, 0.0f, -t * 0.5f);
    tex_mtx(GX_TEXMTX1, 1.7f, 0.62f, 0.31f, -t * 0.5f * 0.62f * 0.93f);
    GX_SetNumTexGens(3);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX1);
    depth_coord(GX_TEXCOORD2, GX_TEXMTX2, CLEAR_NEAR, CLEAR_FAR);
    tex_bind(&g_tx_ripple, GX_TEXMAP0);
    tex_bind(&g_tx_ramp, GX_TEXMAP1);
    GX_SetNumTevStages(3);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_RASC, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP0, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_CPREV, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    // the surface closes over with distance
    GX_SetTevKAlphaSel(GX_TEVSTAGE2, GX_TEV_KASEL_1);
    GX_SetTevOrder(GX_TEVSTAGE2, GX_TEXCOORD2, GX_TEXMAP1, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE2, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV);
    GX_SetTevAlphaIn(GX_TEVSTAGE2, GX_CA_APREV, GX_CA_KONST, GX_CA_TEXA, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

// foam: two streak layers moving at the water's own speed; alpha = vertex foam x streak density
static void setup_foam(float t) {
    tex_mtx(GX_TEXMTX0, 1.25f, 1.6f, 0.0f, -t * 0.5f * 1.6f);
    tex_mtx(GX_TEXMTX1, 0.8f, 0.9f, 0.43f, -t * 0.5f * 0.9f * 1.08f);
    GX_SetNumTexGens(2);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX1);
    tex_bind(&g_tx_foam, GX_TEXMAP0);
    GX_SetNumTevStages(2);
    GX_SetNumChans(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_RASC, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV);
    GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_APREV);
    GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

void terrain_draw_water(void) {
    float t = g_anim;
    load_identity_model();
    gfx_blend(BLEND_ALPHA);
    gfx_cull(GX_CULL_NONE);
    gfx_depth(true, true);
    if (s_lagoon && v3_dist(s_lagoon_c, g_fr.eye) < 200.0f) {
        // the tide has none of the river's hurry
        setup_body(t * 0.2f);
        draw_mesh(s_lagoon, COST_WATER);
        gfx_depth(true, false);
        setup_foam(t * 0.2f);
        draw_mesh(s_surf, COST_WATER);
        gfx_depth(true, true);
    }
    setup_body(t);
    for (int i = 0; i < s_nch; i++)
        if (water_vis(&s_ch[i])) draw_mesh(s_ch[i].water[chunk_far(&s_ch[i])], COST_WATER);
    gfx_depth(true, false);
    setup_foam(t);
    for (int i = 0; i < s_nch; i++)
        if (water_vis(&s_ch[i])) draw_mesh(s_ch[i].foam[chunk_far(&s_ch[i])], COST_WATER);
    // sun glitter, only where red says sunlight: skylight is blue and would light flecks in the shade
    gfx_blend(BLEND_ADD);
    GX_SetTevSwapModeTable(GX_TEV_SWAP2, GX_CH_RED, GX_CH_RED, GX_CH_RED, GX_CH_ALPHA);
    depth_coord(GX_TEXCOORD2, GX_TEXMTX2, 13.0f, 32.0f);
    GX_SetNumTexGens(3);
    tex_bind(&g_tx_ramp, GX_TEXMAP1);
    tex_mtx(GX_TEXMTX0, 3.0f, 2.2f, 0.0f, -t * 0.5f * 2.2f);
    tex_mtx(GX_TEXMTX1, 2.6f, 1.9f, 0.21f, -t * 0.5f * 1.9f * 1.12f);
    tex_bind(&g_tx_glint, GX_TEXMAP0);
    GX_SetTevKColor(GX_KCOLOR0, rgba(255, 244, 222, 170));
    GX_SetNumTevStages(5);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP2, GX_TEV_SWAP0);
    GX_SetTevKColor(GX_KCOLOR1, rgb(186, 186, 186));
    GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K1);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_KONST, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_4, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_CPREV, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    // two fleck layers drifting at slightly different speeds: they only flash where they cross
    GX_SetTevOrder(GX_TEVSTAGE2, GX_TEXCOORD1, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE2, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_CPREV, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_4, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    // none under the foam, tinted by the sun; konst alpha sets the overall strength
    GX_SetTevKColorSel(GX_TEVSTAGE3, GX_TEV_KCSEL_K0);
    GX_SetTevKAlphaSel(GX_TEVSTAGE3, GX_TEV_KASEL_K0_A);
    GX_SetTevOrder(GX_TEVSTAGE3, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE3, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE3, GX_CC_ZERO, GX_CC_CPREV, GX_CC_KONST, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE3, GX_CA_KONST, GX_CA_ZERO, GX_CA_RASA, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    // and it dies away before the flecks shrink to noise
    GX_SetTevOrder(GX_TEVSTAGE4, GX_TEXCOORD2, GX_TEXMAP1, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE4, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE4, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV);
    GX_SetTevAlphaIn(GX_TEVSTAGE4, GX_CA_APREV, GX_CA_ZERO, GX_CA_TEXA, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE4, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE4, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    for (int i = 0; i < s_nch; i++) {
        const Chunk* ch = &s_ch[i];
        if (water_vis(ch) && v3_dist(ch->c, g_fr.eye) - ch->wr < 32.0f) draw_mesh(ch->foam[0], COST_WATER);
    }
    gfx_depth(true, true);
    gfx_cull(GX_CULL_BACK);
    gfx_blend(BLEND_OFF);
}

void terrain_draw_falls(void) {
    if (!s_fall || !fr_visible(s_head_c, 34.0f)) return;
    float t = g_anim;
    load_identity_model();
    gfx_blend(BLEND_ALPHA);
    gfx_cull(GX_CULL_NONE);
    gfx_depth(true, false);
    baked_light();
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0);
    tex_bind(&g_tx_fall, GX_TEXMAP0);
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_RASC, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    Mesh* ms[2] = {s_fall_wide, s_fall};
    for (int k = 0; k < 2; k++) {
        tex_mtx(GX_TEXMTX0, k ? 1.0f : 0.7f, 1.0f, k * 0.37f, -t * (k ? 1.5f : 1.15f));
        bind_arrays(ms[k]);
        GX_CallDispList(ms[k]->dl, ms[k]->dl_size);
        gfx_count(ms[k]->ntris, 1);
    }
    gfx_depth(true, true);
    gfx_cull(GX_CULL_BACK);
    gfx_blend(BLEND_OFF);
}

V3 terrain_falls_base(void) { return s_fall_base; }

// a point on the bank surface, e metres out from the water's edge (vegetation, spectators)
V3 terrain_bank_point(int i, int side, float e) {
    i = clampi(i, 0, g_crs.n - 1);
    int k = 0;
    while (k < BCOLS - 2 && E_COL[k + 1] < e) k++;
    V3 a = bank_pos(i, side, k), b = bank_pos(i, side, k + 1);
    return v3_lerp(a, b, saturate((e - E_COL[k]) / (E_COL[k + 1] - E_COL[k])));
}
