// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the drum circle on the night beach: fire, stones, drums, mats and the light they share.
// static props bake moon and firelight into vertex colours and flicker through their tint;
// characters take the fire as their sun, aimed per drummer, so faces light from the fire side
#include "beat.h"
#include "../../core/crowd.h"
#include "../../core/mem.h"
#include "../../core/world.h"

Mtx g_circle;
ArtState g_art;

typedef struct { float r, g, b; } C3;
static C3 c3(float r, float g, float b) { C3 c = {r, g, b}; return c; }
static C3 c3_add(C3 a, C3 b) { return c3(a.r + b.r, a.g + b.g, a.b + b.b); }
static C3 c3_s(C3 a, float s) { return c3(a.r * s, a.g * s, a.b * s); }

#define AMB_C  c3(0.060f, 0.075f, 0.150f)
#define MOON_C c3(0.20f, 0.25f, 0.40f)
#define FIRE_C c3(1.00f, 0.54f, 0.22f)

#define N_EMBER 72
#define N_SMOKE 12
#define N_FLAME 13

typedef struct { V3 p, v; float life, age, size, seed; } Mote;

static Mesh *s_m_stones, *s_m_logs, *s_m_ash, *s_m_coals, *s_m_drum, *s_m_head, *s_m_pool, *s_m_mat, *s_m_wall, *s_m_drum_sh;
static Texture s_tx_flame[3], s_tx_head, s_tx_ring;
static V3 s_moon_l;       // toward the moon, circle space
static Rng s_rng;
static Mote s_ember[N_EMBER], s_smoke[N_SMOKE];
static float s_flick, s_flick_v, s_ember_acc, s_smoke_acc;
static int s_shadow_peb[SEATS], s_shadow_drum[SEATS];
static V3 s_light;        // flickering light position, circle space

// friends dancing in the firelight just outside the circle
typedef struct { const Peb* peb; V3 pos; float yaw, phase, spin_t; PebPose pose; int move; } Dancer;
static Dancer s_dancer[DANCERS];

// fireworks over the sea: a rising shell, then a burst of sparks that fall and fade
#define N_SHELL 6
#define N_SPARK 56
typedef struct { V3 p, v; } Spark;
typedef struct { bool on, burst; V3 p, v; float t, fuse; GXColor c; Spark s[N_SPARK]; } Shell;
static Shell s_shell[N_SHELL];
static float s_flash;

// lanterns along the pier, far across the water
#define N_LANTERN 16
static V3 s_lantern[N_LANTERN];
static int s_nlantern;

V3 circ_w(V3 p) { return mtx_apply(g_circle, p); }
float art_flicker(void) { return s_flick; }

// ---------------------------------------------------------------- light

static C3 light_at(V3 p, V3 n) {
    C3 c = c3_s(AMB_C, 0.8f + 0.5f * (0.5f + 0.5f * n.y));
    c = c3_add(c, c3_s(MOON_C, maxf(0, v3_dot(n, s_moon_l))));
    V3 d = v3_sub(v3(0, FIRE_LIGHT_Y, 0), p);
    float dist = maxf(v3_len(d), 0.05f);
    V3 l = v3_scale(d, 1.0f / dist);
    // a little wrap: rough wood, rope and sand let the light creep past the terminator
    float ndl = maxf(0, v3_dot(n, l) * 0.82f + 0.18f);
    float att = 2.9f / (1.0f + 1.25f * dist * dist);
    return c3_add(c, c3_s(FIRE_C, ndl * att));
}

// rewrites vertex colours with baked light; xf maps mesh space to circle space
static void bake(Mesh* m, Mtx xf) {
    if (!m || !m->clr) return;
    for (int i = 0; i < m->nverts; i++) {
        V3 p = v3(m->pos[i * 3], m->pos[i * 3 + 1], m->pos[i * 3 + 2]);
        V3 n = v3(m->nrm[i * 3], m->nrm[i * 3 + 1], m->nrm[i * 3 + 2]);
        if (xf) {
            p = mtx_apply(xf, p);
            n = mtx_apply_dir(xf, n);
        }
        n = v3_norm(n);
        u8* c = m->clr + i * 4;
        C3 L = light_at(p, n);
        c[0] = (u8)clampf(c[0] * L.r, 0, 255);
        c[1] = (u8)clampf(c[1] * L.g, 0, 255);
        c[2] = (u8)clampf(c[2] * L.b, 0, 255);
    }
    DCFlushRange(m->clr, m->nverts * 4);
}

// ---------------------------------------------------------------- textures

static float hash2(int x, int y, u32 s) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u + s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return ((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}

static float vnoise(float x, float y, u32 s) {
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    float a = hash2(ix, iy, s), b = hash2(ix + 1, iy, s), c = hash2(ix, iy + 1, s), d = hash2(ix + 1, iy + 1, s);
    return lerpf(lerpf(a, b, fx), lerpf(c, d, fx), fy);
}

// a tongue of flame: wide rounded base at the bottom row, ragged tip at the top
static void make_flame(u8* px, int w, int h, u32 seed, float lean) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float v = (y + 0.5f) / h, u = (x + 0.5f) / w;
            float up = 1 - v;
            float cx = 0.5f + lean * up * up + 0.05f * (vnoise(up * 3.0f, 0.5f, seed) - 0.5f);
            float hw = 0.44f * sqrtf(saturate(v * 1.1f)) * sqrtf(saturate((1 - v) * 7.0f));
            float d = hw > 0.001f ? fabsf(u - cx) / hw : 9;
            float n = vnoise(u * 5.0f, up * 7.0f, seed + 7) * 0.6f + vnoise(u * 11.0f, up * 15.0f, seed + 3) * 0.4f;
            float body = 1 - smoothstep(0.45f, 1.0f, d + (n - 0.5f) * 0.5f * up);
            body *= smoothstep(0.0f, 0.3f, v + (n - 0.5f) * 0.35f);
            float hot = saturate(1 - d) * smoothstep(0.25f, 0.9f, v);
            u8* p = px + (y * w + x) * 4;
            p[0] = p[1] = p[2] = (u8)(255 * saturate(0.45f + 0.55f * hot));
            p[3] = (u8)(255 * saturate(body));
        }
}

// stretched goatskin: mottled cream, a darker band where the rim bites, a worn centre
static void make_head(u8* px, int n) {
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            float u = (x + 0.5f) / n * 2 - 1, v = (y + 0.5f) / n * 2 - 1;
            float r = sqrtf(u * u + v * v);
            float m = vnoise(u * 6 + 3, v * 6 + 3, 11) * 0.6f + vnoise(u * 17, v * 17, 5) * 0.4f;
            float k = 0.86f + 0.16f * (m - 0.5f);
            k *= 1 - 0.30f * smoothstep(0.78f, 0.97f, r);
            k *= 1 - 0.10f * (1 - smoothstep(0.0f, 0.35f, r));
            k *= 1 - 0.45f * smoothstep(0.97f, 1.0f, r);
            u8* p = px + (y * n + x) * 4;
            p[0] = (u8)clampf(236 * k, 0, 255);
            p[1] = (u8)clampf(214 * k, 0, 255);
            p[2] = (u8)clampf(172 * k, 0, 255);
            p[3] = 255;
        }
}

// ---------------------------------------------------------------- meshes

// surface of revolution round +y: profile (r, y) bottom to top, band i coloured col[i]
static void lathe(Mtx xf, const float* r, const float* y, const GXColor* col, int n, int seg) {
    float sr[24], sy[24], pr[24], py[24];
    for (int i = 0; i + 1 < n; i++) {
        float tx = r[i + 1] - r[i], ty = y[i + 1] - y[i], l = sqrtf(tx * tx + ty * ty);
        sr[i] = ty / l;
        sy[i] = -tx / l;
    }
    for (int i = 0; i < n; i++) {
        int a = i > 0 ? i - 1 : 0, b = i < n - 1 ? i : n - 2;
        float nx = sr[a] + sr[b], ny = sy[a] + sy[b], l = sqrtf(nx * nx + ny * ny);
        pr[i] = nx / l;
        py[i] = ny / l;
    }
    for (int i = 0; i + 1 < n; i++) {
        // a crease keeps its own face normal; gentle bends share the averaged one
        bool sa = sr[i] * pr[i] + sy[i] * py[i] > 0.82f, sb = sr[i] * pr[i + 1] + sy[i] * py[i + 1] > 0.82f;
        float nar = sa ? pr[i] : sr[i], nay = sa ? py[i] : sy[i];
        float nbr = sb ? pr[i + 1] : sr[i], nby = sb ? py[i + 1] : sy[i];
        for (int j = 0; j < seg; j++) {
            float a0 = j * TAU_F / seg, a1 = (j + 1) * TAU_F / seg;
            float c0 = cosf(a0), s0 = -sinf(a0), c1 = cosf(a1), s1 = -sinf(a1);
            V3 p00 = v3(r[i] * c0, y[i], r[i] * s0), p01 = v3(r[i] * c1, y[i], r[i] * s1);
            V3 p10 = v3(r[i + 1] * c0, y[i + 1], r[i + 1] * s0), p11 = v3(r[i + 1] * c1, y[i + 1], r[i + 1] * s1);
            V3 n00 = v3(nar * c0, nay, nar * s0), n01 = v3(nar * c1, nay, nar * s1);
            V3 n10 = v3(nbr * c0, nby, nbr * s0), n11 = v3(nbr * c1, nby, nbr * s1);
            if (xf) {
                p00 = mtx_apply(xf, p00); p01 = mtx_apply(xf, p01); p10 = mtx_apply(xf, p10); p11 = mtx_apply(xf, p11);
                n00 = v3_norm(mtx_apply_dir(xf, n00)); n01 = v3_norm(mtx_apply_dir(xf, n01));
                n10 = v3_norm(mtx_apply_dir(xf, n10)); n11 = v3_norm(mtx_apply_dir(xf, n11));
            }
            u16 a = mb_vert(p00, n00, col[i]), b = mb_vert(p01, n01, col[i]);
            u16 c = mb_vert(p11, n11, col[i]), d = mb_vert(p10, n10, col[i]);
            mb_quad(a, b, c, d);
        }
    }
}

// a hand-carved goblet drum: foot, slim waist, flared bowl, rope rings and diagonal lacing
static void build_drum(void) {
    static const float R[] = {0.118f, 0.124f, 0.118f, 0.086f, 0.066f, 0.064f, 0.078f, 0.112f, 0.138f, 0.150f, 0.153f, 0.151f, 0.138f};
    static const float Y[] = {0.000f, 0.016f, 0.034f, 0.080f, 0.140f, 0.170f, 0.205f, 0.262f, 0.318f, 0.356f, 0.372f, DRUM_H + 0.003f, DRUM_H - 0.006f};
    GXColor wood = rgb(118, 66, 38), dark = rgb(84, 46, 28), band = rgb(140, 84, 48);
    GXColor col[] = {dark, dark, wood, wood, band, wood, wood, wood, wood, dark, rgb(222, 204, 168), rgb(222, 204, 168), rgb(222, 204, 168)};
    mb_begin(0);
    lathe(NULL, R, Y, col, ARRAY_LEN(R), 22);
    // rope: a ring under the head and one round the waist, joined by crossing cords
    GXColor rope = rgb(206, 186, 146);
    Mtx m;
    mtx_trs(m, v3(0, 0.348f, 0), 0, v3(1, 1, 1));
    mb_torus(m, 0.152f, 0.0085f, 22, 5, rope);
    mtx_trs(m, v3(0, 0.168f, 0), 0, v3(1, 1, 1));
    mb_torus(m, 0.069f, 0.0075f, 16, 5, rope);
    const int K = 14;
    for (int k = 0; k < K; k++) {
        for (int s = 0; s < 2; s++) {
            float a0 = (k + 0.5f * s) * TAU_F / K, a1 = a0 + (s ? -1 : 1) * TAU_F / K * 0.5f;
            V3 top = v3(cosf(a0) * 0.152f, 0.346f, -sinf(a0) * 0.152f), bot = v3(cosf(a1) * 0.071f, 0.172f, -sinf(a1) * 0.071f);
            V3 dir = v3_sub(top, bot), mid = v3_scale(v3_add(top, bot), 0.5f);
            V3 out = v3_norm(v3(mid.x, 0, mid.z));
            // follow the bowl's flare so the cord lies on the wood
            V3 side = v3_norm(v3_cross(dir, out));
            float w = 0.0045f;
            V3 o1 = v3_scale(out, 0.006f);
            u16 a = mb_vert(v3_add(v3_add(bot, o1), v3_scale(side, -w)), out, rope);
            u16 b = mb_vert(v3_add(v3_add(bot, o1), v3_scale(side, w)), out, rope);
            u16 c = mb_vert(v3_add(v3_add(top, o1), v3_scale(side, w)), out, rope);
            u16 d = mb_vert(v3_add(v3_add(top, o1), v3_scale(side, -w)), out, rope);
            mb_quad(a, b, c, d);
            mb_quad(a, d, c, b);
        }
    }
    s_m_drum = mb_end(0);
    // the same outline at a tenth of the triangles, for its shadow
    mb_begin(0);
    static const float SR[] = {0.124f, 0.086f, 0.064f, 0.112f, 0.153f, 0.150f};
    static const float SY[] = {0.000f, 0.080f, 0.170f, 0.262f, 0.372f, DRUM_H};
    GXColor sc[6] = {WHITE, WHITE, WHITE, WHITE, WHITE, WHITE};
    lathe(NULL, SR, SY, sc, 6, 8);
    s_m_drum_sh = mb_end(0);
    // the skin, separate so it can flash and ripple on a hit
    mb_begin(0);
    const int S = 28;
    // it glows through from the fire's side, so it is lit as if it leaned that way
    V3 up = v3_norm(v3(0, 1, 0.5f));
    u16 cen = mb_vert_uv(v3(0, DRUM_H, 0), up, WHITE, 0.5f, 0.5f);
    u16 ring[28];
    for (int i = 0; i < S; i++) {
        float a = i * TAU_F / S;
        ring[i] = mb_vert_uv(v3(cosf(a) * HEAD_R, DRUM_H, -sinf(a) * HEAD_R), up, WHITE, 0.5f + 0.5f * cosf(a), 0.5f + 0.5f * sinf(a));
    }
    for (int i = 0; i < S; i++) mb_tri(cen, ring[i], ring[(i + 1) % S]);
    s_m_head = mb_end(0);
}

// a lumpy, flattened ball with a fractured face: a fire-ring stone, sooty where the flames lick, or
// a coal that glows on top and dies to dark red underneath
#define LUMP_U 12
#define LUMP_V 7
static void lump(Mtx xf, u32 seed, GXColor base, int SU, int SV, bool coal) {
    V3 p[LUMP_V + 1][LUMP_U + 1], n[LUMP_V + 1][LUMP_U + 1];
    float ox = hash2((int)seed, 1, 3) * 40, oz = hash2((int)seed, 2, 5) * 40;
    V3 cut = v3_norm(v3(hash2((int)seed, 3, 7) - 0.5f, 0.6f, hash2((int)seed, 4, 9) - 0.5f));
    for (int j = 0; j <= SV; j++)
        for (int i = 0; i <= SU; i++) {
            float th = PI_F * j / SV, ph = TAU_F * (i % SU) / SU;
            V3 d = v3(sinf(th) * sinf(ph), cosf(th), sinf(th) * cosf(ph));
            float r = 1 + 0.44f * (vnoise(d.x * 1.6f + ox, d.z * 1.6f + oz + d.y, seed) - 0.5f) + 0.16f * (vnoise(d.x * 4 + oz, d.y * 4 + ox, seed + 1) - 0.5f);
            V3 q = v3_scale(d, r);
            float k = v3_dot(q, cut) - 0.7f;
            if (k > 0) q = v3_sub(q, v3_scale(cut, k * 0.9f));
            q.y *= 0.62f;
            p[j][i] = q;
        }
    for (int j = 0; j <= SV; j++)
        for (int i = 0; i <= SU; i++) {
            int jn = j == 0 ? 1 : j == SV ? SV - 1 : j + 1, jp = j == 0 ? 0 : j == SV ? SV : j - 1;
            V3 du = v3_sub(p[j][(i + 1) % SU], p[j][(i + SU - 1) % SU]);
            V3 dv = v3_sub(p[jn][i % SU], p[jp][i % SU]);
            V3 nn = j == 0 ? v3(0, 1, 0) : j == SV ? v3(0, -1, 0) : v3_cross(dv, du);
            n[j][i] = v3_norm(nn);
        }
    u16 b0 = mb_count();
    for (int j = 0; j <= SV; j++)
        for (int i = 0; i <= SU; i++) {
            V3 w = mtx_apply(xf, p[j][i]), wn = v3_norm(mtx_apply_dir(xf, n[j][i]));
            float mott = 0.85f + 0.3f * vnoise(w.x * 9 + ox, w.z * 9 + w.y * 7, seed + 2);
            GXColor c = color_scale(base, mott);
            if (coal) {
                float glow = saturate(0.35f + 0.65f * wn.y + 1.3f * (vnoise(w.x * 31 + ox, w.z * 31 + oz, seed + 5) - 0.5f));
                mb_vert(w, wn, color_lerp(rgb(74, 16, 8), base, glow * glow));
                continue;
            }
            float in = saturate(-(w.x * wn.x + w.z * wn.z) / maxf(sqrtf(w.x * w.x + w.z * w.z), 0.01f));
            c = color_lerp(c, rgb(34, 30, 30), 0.55f * in * smoothstep(-0.2f, 0.6f, wn.y + 0.3f));
            mb_vert(w, wn, c);
        }
    for (int j = 0; j < SV; j++)
        for (int i = 0; i < SU; i++) {
            u16 a = b0 + j * (SU + 1) + i, b = a + SU + 1;
            if (j != 0) mb_tri(a, b, a + 1);
            if (j != SV - 1) mb_tri(a + 1, b, b + 1);
        }
}

static void build_fire(void) {
    Rng r = {0x5eed51u};
    Mtx m;
    mb_begin(0);
    const int NS = 14;
    for (int i = 0; i < NS; i++) {
        float a = (i + rng_range(&r, -0.18f, 0.18f)) * TAU_F / NS;
        float sc = rng_range(&r, 0.8f, 1.25f);
        mtx_trs_local(m, v3(cosf(a) * FIRE_R, 0.02f, sinf(a) * FIRE_R), v3(rng_range(&r, -0.25f, 0.25f), -a + rng_range(&r, -0.4f, 0.4f), rng_range(&r, -0.2f, 0.2f)),
                      v3(0.15f * sc, 0.11f * sc, 0.11f * sc));
        int g = 70 + rng_int(&r, 34);
        lump(m, 91 + i * 17, rgb((u8)(g + 6), (u8)(g + 2), (u8)(g - 4)), LUMP_U, LUMP_V, false);
    }
    s_m_stones = mb_end(0);

    mb_begin(0);
    mtx_trs(m, v3(0, 0.012f, 0), 0, v3(FIRE_R - 0.04f, 1, FIRE_R - 0.04f));
    mb_disc(m, 24, rgb(58, 52, 48));
    s_m_ash = mb_end(0);

    // a teepee of split logs leaning into the flames, two more burning down on the ash
    mb_begin(0);
    static const float LR[] = {0.050f, 0.056f, 0.056f, 0.052f, 0.044f, 0.030f};
    static const float LY[] = {0.00f, 0.03f, 0.45f, 0.70f, 0.90f, 1.00f};
    GXColor bark = rgb(96, 70, 50), wood = rgb(120, 88, 60), chr = rgb(40, 32, 30);
    const GXColor LC[] = {wood, bark, bark, chr, chr, chr};
    for (int i = 0; i < 6; i++) {
        float a = i * TAU_F / 6 + 0.3f + 0.15f * (i & 1);
        float fr = i & 1 ? 0.44f : 0.38f;
        V3 foot = v3(cosf(a) * fr, 0.01f, sinf(a) * fr);
        V3 apex = v3(cosf(a + 0.5f) * 0.06f, 0.46f + 0.05f * (i % 3), sinf(a + 0.5f) * 0.06f);
        V3 d = v3_sub(apex, foot);
        float len = v3_len(d);
        float pitch = acosf(clampf(d.y / len, -1, 1));
        float yaw = atan2f(d.x, d.z);
        Mtx l, tilt, sc, t1;
        // +y of the log leans over by pitch toward its yaw: Ry(yaw) * Rx(pitch) takes +y to +z first
        mtx_trs_local(l, foot, v3(0, yaw, 0), v3(1, 1, 1));
        mtx_trs_local(tilt, v3(0, 0, 0), v3(pitch, 0, 0), v3(1, 1, 1));
        mtx_trs_local(sc, v3(0, 0, 0), v3(0, 0, 0), v3(1, len, 1));
        mtx_mul(t1, tilt, sc);
        mtx_mul(m, l, t1);
        lathe(m, LR, LY, LC, ARRAY_LEN(LR), 7);
    }
    for (int i = 0; i < 2; i++) {
        Mtx l, c;
        mtx_trs_local(l, v3(i ? 0.10f : -0.12f, 0.055f, i ? -0.08f : 0.10f), v3(0, i ? 0.8f : -0.6f, PI_F * 0.5f), v3(1.1f, 0.6f, 1.1f));
        mtx_trs_local(c, v3(0, -0.5f, 0), v3(0, 0, 0), v3(1, 1, 1));
        mtx_mul(m, l, c);
        lathe(m, LR, LY, LC, ARRAY_LEN(LR), 7);
    }
    s_m_logs = mb_end(0);

    // coals glow on their own (drawn unlit, pulsing with the fire)
    mb_begin(0);
    for (int i = 0; i < 26; i++) {
        float a = rng_range(&r, 0, TAU_F), d = sqrtf(rng_f(&r)) * 0.42f;
        float s = rng_range(&r, 0.035f, 0.07f);
        mtx_trs_local(m, v3(cosf(a) * d, 0.022f, sinf(a) * d), v3(0, rng_range(&r, 0, TAU_F), 0), v3(s, s * 0.85f, s * 0.8f));
        u8 g = (u8)rng_range(&r, 80, 160);
        lump(m, 401 + i * 13, rgb(255, g, (u8)(g / 4)), 7, 4, true);
    }
    s_m_coals = mb_end(0);
}

// woven mats under the drummers: stripes in faded indigo, rust and natural fibre
static void build_mat(void) {
    mb_begin(0);
    static const GXColor st[] = {{196, 176, 138, 255}, {150, 70, 48, 255}, {196, 176, 138, 255}, {58, 70, 104, 255}, {196, 176, 138, 255},
                                 {150, 70, 48, 255}, {196, 176, 138, 255}};
    const int N = ARRAY_LEN(st);
    float w = 0.92f, d = 0.72f;
    for (int i = 0; i < N; i++) {
        float z0 = -d * 0.5f + d * i / N, z1 = -d * 0.5f + d * (i + 1) / N;
        for (int k = 0; k < 6; k++) {
            float x0 = -w * 0.5f + w * k / 6, x1 = -w * 0.5f + w * (k + 1) / 6;
            // a slight weave texture: alternate cells a touch lighter
            GXColor c = ((i + k) & 1) ? color_scale(st[i], 0.93f) : st[i];
            u16 a = mb_vert(v3(x0, 0.008f, z1), v3(0, 1, 0), c), b = mb_vert(v3(x1, 0.008f, z1), v3(0, 1, 0), c);
            u16 e = mb_vert(v3(x1, 0.008f, z0), v3(0, 1, 0), c), f = mb_vert(v3(x0, 0.008f, z0), v3(0, 1, 0), c);
            mb_quad(a, b, e, f);
        }
    }
    s_m_mat = mb_end(0);
}

// the night ground: a layer over the island's sand that modulates it 2x (128 = unchanged), so
// the grain survives while the moonlit beach sinks to deep blue and the fire warms its circle
static GXColor ground_col(float r) {
    float f = 1.0f / (1.0f + 0.05f * r * r);
    float k = 1.5f * f;
    C3 c = c3(0.24f + 0.95f * k, 0.28f + 0.55f * k, 0.44f + 0.18f * k);
    // hand back to the world's own light at the edge, where fog already swallows the beach
    float e = smoothstep(24.0f, 30.0f, r);
    c = c3(lerpf(c.r, 1, e), lerpf(c.g, 1, e), lerpf(c.b, 1, e));
    return rgb((u8)clampf(c.r * 128, 0, 255), (u8)clampf(c.g * 128, 0, 255), (u8)clampf(c.b * 128, 0, 255));
}

static void build_pool(void) {
    V3 o = circ_w(v3(0, 0, 0));
    const int NR = 22, NA = 48;
    float rmax = 30.0f;
    mb_begin(0);
    static u16 idx[23][48];
    for (int i = 0; i <= NR; i++) {
        float t = (float)i / NR, r = rmax * (t * t * 0.75f + t * 0.25f);
        for (int k = 0; k < NA; k++) {
            float a = k * TAU_F / NA;
            V3 lp = v3(cosf(a) * r, 0, sinf(a) * r);
            V3 wp = circ_w(lp);
            float h = world_island_height(wp.x, wp.z);
            // rides just above small ground clutter so pebbles darken with the sand
            lp.y = maxf(h, 0.02f) - o.y + 0.05f;
            GXColor c = h < 0.03f ? rgb(128, 128, 128) : ground_col(r);
            idx[i][k] = mb_vert(lp, v3(0, 1, 0), c);
        }
    }
    for (int i = 0; i < NR; i++)
        for (int k = 0; k < NA; k++) {
            int k1 = (k + 1) % NA;
            mb_quad(idx[i][k], idx[i][k1], idx[i + 1][k1], idx[i + 1][k]);
        }
    s_m_pool = mb_end(0);
}

// the night beyond the firelight: a wall of multiplied darkness round the circle. anything seen
// through it (the beach furniture, the palms, the foot of the hill) sinks toward night blue; the
// sky above it and the sea drawn after it keep the world's own light
#define WALL_R 8.5f
static void build_wall(void) {
    // it starts from nothing at the foot and thickens over the first meter: sand just beyond is seen
    // through the foot, sand farther off through more of it, so the circle's edge is a slope and no line
    enum { NA = 40, NV = 8 };
    static const float VY[NV] = {-0.1f, 0.12f, 0.45f, 0.95f, 1.7f, 3.5f, 6.5f, 11.0f};
    static const float VK[NV] = {1.0f, 1.0f, 0.42f, 0.0f, 0.08f, 0.35f, 0.7f, 1.0f};
    mb_begin(0);
    u16 idx[NV][NA];
    for (int j = 0; j < NV; j++) {
        // 128 = unchanged (dst * src * 2)
        C3 c = c3(lerpf(0.75f, 1, VK[j]), lerpf(0.78f, 1, VK[j]), lerpf(0.88f, 1, VK[j]));
        GXColor g = rgb((u8)(c.r * 128), (u8)(c.g * 128), (u8)(c.b * 128));
        for (int k = 0; k < NA; k++) {
            float a = k * TAU_F / NA;
            idx[j][k] = mb_vert(v3(cosf(a) * WALL_R, VY[j], sinf(a) * WALL_R), v3(-cosf(a), 0, -sinf(a)), g);
        }
    }
    for (int j = 0; j + 1 < NV; j++)
        for (int k = 0; k < NA; k++) {
            int k1 = (k + 1) % NA;
            mb_quad(idx[j][k], idx[j][k1], idx[j + 1][k1], idx[j + 1][k]);
        }
    s_m_wall = mb_end(0);
}

// ---------------------------------------------------------------- init / free

// walks the pier from its far end back to the shore and hangs a lantern on every other post
static void find_lanterns(void) {
    s_nlantern = 0;
    V3 e = world_spot(SPOT_PIER_END);
    float deck = e.y;
    // the walkway joins the end deck somewhere along its landward side
    float best_z = e.z, run = 0, cur = 0, z0 = 0;
    for (float z = e.z - 7; z <= e.z + 7; z += 0.25f) {
        float h = world_island_height(e.x - 9.5f, z);
        if (fabsf(h - deck) < 0.12f) {
            if (cur == 0) z0 = z;
            cur += 0.25f;
            if (cur > run) { run = cur; best_z = z0 + cur * 0.5f; }
        } else {
            cur = 0;
        }
    }
    if (run < 1.5f) return;
    for (float x = e.x - 8.0f; x > e.x - 80 && s_nlantern + 2 <= N_LANTERN; x -= 4.8f) {
        float h = world_island_height(x, best_z);
        if (fabsf(h - deck) > 0.2f) break;
        for (int k = -1; k <= 1; k += 2) s_lantern[s_nlantern++] = v3(x, deck + 1.05f, best_z + k * 1.33f);
    }
}

void art_init(u32 seed, const Peb* dancers[DANCERS]) {
    s_rng.s = seed * 2654435761u + 0x1234567u;
    V3 sd;
    gfx_sun_get(&sd, NULL, NULL);
    V3 to_moon = v3_scale(v3_norm(sd), -1);
    // world -> circle for a direction: the transpose of the rotation part
    s_moon_l = v3_norm(v3(g_circle[0][0] * to_moon.x + g_circle[1][0] * to_moon.y + g_circle[2][0] * to_moon.z,
                          g_circle[0][1] * to_moon.x + g_circle[1][1] * to_moon.y + g_circle[2][1] * to_moon.z,
                          g_circle[0][2] * to_moon.x + g_circle[1][2] * to_moon.y + g_circle[2][2] * to_moon.z));
    u8* px = pi_alloc(64 * 64 * 4, 32, "beat tex scratch");
    for (int i = 0; i < 3; i++) {
        make_flame(px, 32, 64, 17 + i * 31, (i - 1) * 0.12f);
        tex_create_mip(&s_tx_flame[i], 32, 64, px, GX_TF_IA8, false, 3);
    }
    make_head(px, 64);
    tex_create_mip(&s_tx_head, 64, 64, px, GX_TF_RGB565, false, 4);
    // a soft ring for the skin ringing out under a stroke
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float dx = x + 0.5f - 32, dy = y + 0.5f - 32, r = sqrtf(dx * dx + dy * dy) / 30.0f;
            float a = expf(-(r - 0.82f) * (r - 0.82f) * 90.0f);
            u8* q = px + (y * 64 + x) * 4;
            q[0] = q[1] = q[2] = 255;
            q[3] = (u8)(255 * saturate(a));
        }
    tex_create_mip(&s_tx_ring, 64, 64, px, GX_TF_IA8, false, 4);
    pi_free(px);

    build_fire();
    bake(s_m_stones, NULL);
    bake(s_m_logs, NULL);
    bake(s_m_ash, NULL);
    build_drum();
    // every drum sits at the same distance facing the fire, so one bake serves all four
    Mtx dm;
    mtx_trs(dm, v3(0, 0, SEAT_R - DRUM_FWD), PI_F, v3(1, 1, 1));
    bake(s_m_drum, dm);
    bake(s_m_head, dm);
    build_mat();
    Mtx mm;
    mtx_trs(mm, v3(0, 0, SEAT_R + 0.05f), PI_F, v3(1, 1, 1));
    bake(s_m_mat, mm);
    build_pool();
    build_wall();

    memset(s_ember, 0, sizeof s_ember);
    memset(s_smoke, 0, sizeof s_smoke);
    s_flick = 1;
    s_flick_v = 0;
    s_ember_acc = s_smoke_acc = 0;
    s_light = v3(0, FIRE_LIGHT_Y, 0);
    memset(s_shell, 0, sizeof s_shell);
    s_flash = 0;
    find_lanterns();
    // dancers stand beyond the drums, mostly between the circle and the sea
    static const float DA[DANCERS] = {-1.98f, 1.92f, -2.72f, 2.66f, 3.10f};
    static const float DR[DANCERS] = {4.05f, 4.2f, 4.5f, 4.35f, 5.1f};
    for (int d = 0; d < DANCERS; d++) {
        Dancer* D = &s_dancer[d];
        memset(D, 0, sizeof *D);
        D->peb = dancers[d];
        D->pos = v3(sinf(DA[d]) * DR[d], 0, cosf(DA[d]) * DR[d]);
        D->yaw = atan2f(-D->pos.x, -D->pos.z);
        D->phase = rng_range(&s_rng, 0, 1);
        D->move = d % 3;
        pose_reset(&D->pose);
        D->pose.anim = PEB_IDLE;
        D->pose.t = d * 1.3f;
    }
}

void art_free(void) {
    Mesh** all[] = {&s_m_stones, &s_m_logs, &s_m_ash, &s_m_coals, &s_m_drum, &s_m_head, &s_m_pool, &s_m_mat, &s_m_wall, &s_m_drum_sh};
    for (int i = 0; i < ARRAY_LEN(all); i++) {
        mesh_free(*all[i]);
        *all[i] = NULL;
    }
    for (int i = 0; i < 3; i++) tex_free(&s_tx_flame[i]);
    tex_free(&s_tx_head);
    tex_free(&s_tx_ring);
}

// ---------------------------------------------------------------- simulation

static void spawn_ember(float speed) {
    for (int i = 0; i < N_EMBER; i++) {
        Mote* e = &s_ember[i];
        if (e->life > 0) continue;
        float a = rng_range(&s_rng, 0, TAU_F), d = rng_range(&s_rng, 0, 0.25f);
        e->p = v3(cosf(a) * d, rng_range(&s_rng, 0.25f, 0.6f), sinf(a) * d);
        e->v = v3(rng_range(&s_rng, -0.25f, 0.25f), rng_range(&s_rng, 0.7f, 1.5f) * speed, rng_range(&s_rng, -0.25f, 0.25f));
        e->life = rng_range(&s_rng, 1.2f, 2.6f);
        e->age = 0;
        e->size = rng_range(&s_rng, 0.018f, 0.034f);
        e->seed = rng_range(&s_rng, 0, 100);
        return;
    }
}

void art_burst(int seat, int type, float pow) {
    if (seat < 0 || seat >= SEATS) return;
    ArtSeat* S = &g_art.seat[seat];
    S->hit_t = 0;
    S->hit_type = type;
    S->hit_pow = pow;
    S->hit_side = S->hit_side > 0 ? -1.0f : 1.0f;
    // the fire answers strong hits with a puff of sparks
    if (pow > 0.8f)
        for (int k = 0; k < 3; k++) spawn_ember(1.3f);
}

// a shell from the far side of the surf: gold, ember, sea green and white, deep enough to hold their
// color when they add to the night sky
void art_firework(float pow) {
    for (int i = 0; i < N_SHELL; i++) {
        Shell* s = &s_shell[i];
        if (s->on) continue;
        memset(s, 0, sizeof *s);
        s->on = true;
        s->p = v3(rng_range(&s_rng, -9, 9), 0.5f, rng_range(&s_rng, -26, -18));
        s->v = v3(rng_range(&s_rng, -1, 1), rng_range(&s_rng, 13, 16) * (0.85f + 0.15f * pow), rng_range(&s_rng, -0.5f, 0.5f));
        s->fuse = rng_range(&s_rng, 0.9f, 1.25f);
        static const GXColor C[] = {{255, 176, 56, 255}, {255, 232, 196, 255}, {255, 92, 44, 255}, {60, 214, 160, 255}, {255, 176, 56, 255}};
        s->c = C[rng_int(&s_rng, ARRAY_LEN(C))];
        return;
    }
}

static void fireworks_update(void) {
    s_flash = approach(s_flash, 0, 5.0f);
    for (int i = 0; i < N_SHELL; i++) {
        Shell* s = &s_shell[i];
        if (!s->on) continue;
        s->t += DT;
        if (!s->burst) {
            s->v.y -= 9.8f * DT;
            s->p = v3_add(s->p, v3_scale(s->v, DT));
            if (s->t >= s->fuse) {
                s->burst = true;
                s->t = 0;
                s_flash = maxf(s_flash, 0.8f);
                for (int k = 0; k < N_SPARK; k++) {
                    // an even shell: points on a sphere, a little ragged
                    float z = 1 - 2 * (k + 0.5f) / N_SPARK, r = sqrtf(maxf(0, 1 - z * z)), a = k * 2.39996f;
                    float sp = rng_range(&s_rng, 5.2f, 6.4f);
                    s->s[k].p = s->p;
                    s->s[k].v = v3_add(v3_scale(v3(r * cosf(a), z, r * sinf(a)), sp), v3_scale(s->v, 0.3f));
                }
                sfx_play(SFX_CANNON, 0.22f, 1.5f + rng_range(&s_rng, -0.1f, 0.1f), clampf(s->p.x / 10, -0.8f, 0.8f));
            }
        } else {
            for (int k = 0; k < N_SPARK; k++) {
                Spark* q = &s->s[k];
                q->v = v3_scale(q->v, 1 - 1.6f * DT);
                q->v.y -= 3.2f * DT;
                q->p = v3_add(q->p, v3_scale(q->v, DT));
            }
            if (s->t > 2.4f) s->on = false;
        }
    }
}

static void dancers_update(void) {
    float b = g_art.beat, party = g_art.party;
    for (int d = 0; d < DANCERS; d++) {
        Dancer* D = &s_dancer[d];
        PebPose* P = &D->pose;
        P->t += DT;
        D->spin_t += DT;
        float ph = b + D->phase * 0.5f;
        // a bounce on every beat, a sway across every two, bigger as the fire grows
        float bounce = powf(0.5f + 0.5f * cosf(ph * TAU_F), 2.0f);
        float sway = sinf(ph * PI_F);
        P->anim = PEB_IDLE;
        P->squash = -0.05f * bounce * (0.4f + party);
        P->lean = 0.06f * sway * (0.5f + party) + (D->move == 1 ? 0.05f * bounce : 0);
        P->face = party > 0.75f ? FACE_GRIN : party > 0.45f ? FACE_HAPPY : FACE_AUTO;
        P->look_x = 0.3f * sway;
        P->look_y = 0;
        if (g_art.fireworks > 0 || (party > 0.92f && D->move == 2)) P->anim = PEB_CHEER;
        else if (party > 0.7f && D->move == 0 && fmodf(b, 16.0f) > 12) P->anim = PEB_WAVE;
        // arms: clapping on the beat, up and swaying, or pumping from the elbows
        float w = P->anim == PEB_IDLE ? 1 : 0, clap = powf(0.5f + 0.5f * cosf(ph * TAU_F), 3.0f), reach = 0.4f + 0.6f * party;
        for (int k = 0; k < 2; k++) {
            float s = k ? 1.0f : -1.0f, alt = sinf(ph * PI_F + k * PI_F);
            V3 h = D->move == 0   ? v3(s * lerpf(0.05f + 0.12f * reach, 0.022f, clap), 0.15f + 0.03f * reach, 0.19f)
                   : D->move == 1 ? v3(s * 0.19f + 0.07f * sway * reach, lerpf(0.1f, 0.4f, smoothstep(0.5f, 0.85f, party)) + 0.03f * bounce, 0.1f)
                                  : v3(s * 0.17f, 0.07f + 0.05f * alt * reach, 0.13f + 0.07f * alt * reach);
            P->hand_at[k] = h;
            P->hand_w[k] = approach(P->hand_w[k], w, 8.0f);
        }
    }
}

void art_update(void) {
    g_art.t += DT;
    dancers_update();
    fireworks_update();
    // fire flicker: a damped spring kicked by noise, plus the music's flare
    float kick = (rng_f(&s_rng) - 0.5f) * 3.2f;
    s_flick_v += (kick - (s_flick - 1.0f) * 40.0f) * DT - s_flick_v * 5.0f * DT;
    s_flick += s_flick_v * DT;
    s_flick = clampf(s_flick, 0.78f, 1.18f);
    g_art.flare = approach(g_art.flare, 0, 5.0f);
    s_light = v3(0.04f * sinf(g_art.t * 7.3f), FIRE_LIGHT_Y + 0.05f * (s_flick - 1), 0.04f * cosf(g_art.t * 5.9f));
    for (int i = 0; i < SEATS; i++) g_art.seat[i].hit_t += DT;

    s_ember_acc += DT * (10.0f + 16.0f * g_art.heat + 40.0f * g_art.flare);
    while (s_ember_acc >= 1) {
        s_ember_acc -= 1;
        spawn_ember(1.0f + 0.5f * g_art.heat);
    }
    for (int i = 0; i < N_EMBER; i++) {
        Mote* e = &s_ember[i];
        if (e->life <= 0) continue;
        e->age += DT;
        if (e->age >= e->life) { e->life = 0; continue; }
        // curling updraft: sideways drift from smooth noise, slowing as they cool
        float t = g_art.t + e->seed;
        e->v.x += (sinf(t * 2.3f) * 0.9f + sinf(t * 5.1f) * 0.4f) * DT;
        e->v.z += (cosf(t * 1.9f) * 0.9f + cosf(t * 4.3f) * 0.4f) * DT;
        e->v.y *= 1 - 0.35f * DT;
        e->p = v3_add(e->p, v3_scale(e->v, DT));
    }
    s_smoke_acc += DT * 3.0f;
    while (s_smoke_acc >= 1) {
        s_smoke_acc -= 1;
        for (int i = 0; i < N_SMOKE; i++) {
            Mote* s = &s_smoke[i];
            if (s->life > 0) continue;
            s->p = v3(rng_range(&s_rng, -0.1f, 0.1f), 1.0f, rng_range(&s_rng, -0.1f, 0.1f));
            s->v = v3(rng_range(&s_rng, -0.08f, 0.08f) + 0.10f, rng_range(&s_rng, 0.45f, 0.7f), rng_range(&s_rng, -0.08f, 0.08f));
            s->life = rng_range(&s_rng, 3.0f, 4.5f);
            s->age = 0;
            s->size = rng_range(&s_rng, 0.5f, 0.8f);
            s->seed = rng_range(&s_rng, 0, TAU_F);
            break;
        }
    }
    for (int i = 0; i < N_SMOKE; i++) {
        Mote* s = &s_smoke[i];
        if (s->life <= 0) continue;
        s->age += DT;
        if (s->age >= s->life) { s->life = 0; continue; }
        s->p = v3_add(s->p, v3_scale(s->v, DT));
    }
}

// ---------------------------------------------------------------- drawing helpers

static void local_draw(const Mesh* m, V3 pos, float yaw, V3 scl, GXColor tint) {
    Mtx l, w;
    mtx_trs(l, pos, yaw, scl);
    mtx_mul(w, g_circle, l);
    gfx_draw_unlit(m, w, tint);
}

static void peb_world(int i, Mtx w) {
    Mtx l;
    mtx_trs(l, g_art.seat[i].seat, g_art.seat[i].yaw, v3(1, 1, 1));
    mtx_mul(w, g_circle, l);
}

// the fire is each character's sun: aimed from the flames at them, dimmer with distance
static void fire_sun(V3 at_local, float k) {
    V3 d = v3_sub(at_local, s_light);
    float dist = v3_len(d);
    V3 wd = mtx_apply_dir(g_circle, v3_scale(d, 1.0f / maxf(dist, 0.01f)));
    float I = saturate(k * s_flick * 2.6f / (1.0f + 0.30f * dist * dist));
    gfx_sun(wd, rgb((u8)(255 * I), (u8)(190 * I), (u8)(120 * I)), rgb(26, 30, 58));
}

static GXColor flick_tint(float k) {
    float f = clampf(k * (0.86f + 0.14f * s_flick + 0.12f * g_art.flare), 0, 1);
    u8 v = (u8)(255 * f);
    return rgb(v, v, v);
}

void art_draw_shadow_casters(void) {
    for (int i = 0; i < SEATS; i++) {
        s_shadow_peb[i] = s_shadow_drum[i] = -1;
        ArtSeat* S = &g_art.seat[i];
        if (!S->on || !S->peb) continue;
        V3 c = v3_add(S->seat, v3(0, 0.42f, 0));
        fire_sun(c, 1);
        s_shadow_peb[i] = gfx_shadow_begin(circ_w(c), 0.72f);
        if (s_shadow_peb[i] >= 0) {
            Mtx w;
            peb_world(i, w);
            // a silhouette needs no faces or fingers
            peb_draw_lod(S->peb, &S->pose, w, 1);
            gfx_shadow_end();
        }
        V3 dc = v3_add(S->drum, v3(0, DRUM_H * 0.5f * S->drum_sy, 0));
        fire_sun(dc, 1);
        s_shadow_drum[i] = gfx_shadow_begin(circ_w(dc), 0.30f * S->drum_sy);
        if (s_shadow_drum[i] >= 0) {
            local_draw(s_m_drum_sh, S->drum, S->yaw, v3(1, S->drum_sy, 1), WHITE);
            gfx_shadow_end();
        }
    }
}

// how far the light and the flames reach right now: they lift on every beat, more as the fire grows
static float fire_size(void) {
    float fb = g_art.beat - floorf(g_art.beat);
    return (0.75f + 0.45f * g_art.heat + 0.35f * g_art.flare) * (1 + expf(-fb * 7.0f) * (0.04f + 0.08f * g_art.heat));
}
static float fire_glow(void) { return s_flick * (0.8f + 0.2f * g_art.heat) + 0.3f * g_art.flare; }

// the warm breath the fire throws on the sand round it
static void draw_ground_glow(void) {
    V3 o = circ_w(v3(0, 0, 0));
    float size = fire_size(), k = fire_glow();
    gfx_depth(true, false);
    gfx_blend(BLEND_ADD);
    gfx_quads_begin(NULL, 2);
    gfx_quad_ground(v3_add(o, v3(0, 0.03f, 0)), 3.4f * size, 3.4f * size, rgba(255, 120, 50, (u8)clampf(46 * k, 0, 255)));
    gfx_quad_ground(v3_add(o, v3(0, 0.035f, 0)), 1.7f * size, 1.7f * size, rgba(255, 150, 70, (u8)clampf(60 * k, 0, 255)));
    gfx_quads_end();
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
}

void art_draw_scene(void) {
    world_draw_sky();
    // the moon is faint next to the fire: keep everything the world lights in the ramp's cool end
    V3 sd;
    gfx_sun_get(&sd, NULL, NULL);
    gfx_sun(sd, rgb(34, 40, 62), rgb(18, 22, 44));
    world_draw_island();

    float ground = circ_w(v3(0, 0, 0)).y;
    // night ground: dst * src * 2
    gfx_depth(true, false);
    gfx_fog_off();
    GX_SetBlendMode(GX_BM_BLEND, GX_BL_DSTCLR, GX_BL_SRCCLR, GX_LO_CLEAR);
    gfx_draw_unlit(s_m_pool, g_circle, flick_tint(0.94f + 0.06f * g_art.heat));
    gfx_cull(GX_CULL_NONE);
    // nested walls, each a step darker
    static const float WR[4] = {7.0f, 10.0f, 13.5f, 18.5f};
    for (int w = 0; w < 4; w++) {
        Mtx l, m;
        mtx_trs(l, v3(0, 0, 0), 0, v3(WR[w] / WALL_R, 1, WR[w] / WALL_R));
        mtx_mul(m, g_circle, l);
        gfx_draw_unlit(s_m_wall, m, WHITE);
    }
    gfx_cull(GX_CULL_BACK);
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
    world_fog_restore();

    for (int i = 0; i < SEATS; i++) {
        ArtSeat* S = &g_art.seat[i];
        if (!S->on) continue;
        local_draw(s_m_mat, S->seat, S->yaw, v3(1, 1, 1), flick_tint(1));
    }
    // shadows land on sand and mats, under everything standing on them
    float sk = 0.50f * s_flick;
    for (int i = 0; i < SEATS; i++) {
        if (s_shadow_peb[i] >= 0) gfx_shadow_cast(s_shadow_peb[i], ground, sk);
        if (s_shadow_drum[i] >= 0) gfx_shadow_cast(s_shadow_drum[i], ground, sk * 0.9f);
    }

    draw_ground_glow();
    local_draw(s_m_ash, v3(0, 0, 0), 0, v3(1, 1, 1), flick_tint(1));
    // coals breathe brighter than the flicker of the light they throw
    float coal = clampf(0.62f + 0.38f * s_flick + 0.2f * g_art.flare, 0, 1);
    local_draw(s_m_coals, v3(0, 0, 0), 0, v3(1, 1, 1), rgb((u8)(255 * coal), (u8)(255 * coal), (u8)(255 * coal)));
    local_draw(s_m_stones, v3(0, 0, 0), 0, v3(1, 1, 1), flick_tint(1));
    local_draw(s_m_logs, v3(0, 0, 0), 0, v3(1, 1, 1), flick_tint(1));

    for (int i = 0; i < SEATS; i++) {
        ArtSeat* S = &g_art.seat[i];
        if (!S->on) continue;
        // the drum gives on a hit: a quick squash, the skin flashes
        float h = S->hit_t;
        float sq = h < 0.25f ? -0.045f * S->hit_pow * expf(-h * 22.0f) * cosf(h * 60.0f) : 0;
        float dw = 1 + 0.08f * (S->drum_sy - 1);
        V3 scl = v3(dw * (1 - sq * 0.5f), S->drum_sy * (1 + sq), dw * (1 - sq * 0.5f));
        local_draw(s_m_drum, S->drum, S->yaw, scl, flick_tint(1));
        float fl = h < 0.3f ? (1 - h / 0.3f) * S->hit_pow : 0;
        GXColor ht = color_lerp(flick_tint(1), rgb(255, 255, 255), fl);
        Mtx l, hw;
        mtx_trs(l, S->drum, S->yaw, scl);
        mtx_mul(hw, g_circle, l);
        gfx_draw_tex(s_m_head, hw, &s_tx_head, ht, false);
        if (!S->peb) continue;
        Mtx pw;
        peb_world(i, pw);
        fire_sun(v3_add(S->seat, v3(0, 0.5f, 0)), 1 + 0.7f * S->spot);
        gfx_gloss(0.22f);
        peb_draw(S->peb, &S->pose, pw);
        gfx_gloss(0);
    }
    // the dancers, a step back in the half-dark
    for (int d = 0; d < DANCERS; d++) {
        Dancer* D = &s_dancer[d];
        if (!D->peb) continue;
        Mtx l, w;
        mtx_trs(l, D->pos, D->yaw, v3(1, 1, 1));
        mtx_mul(w, g_circle, l);
        V3 wp = circ_w(D->pos);
        gfx_shadow_blob(wp, 0.34f, 0.35f * s_flick);
        fire_sun(v3_add(D->pos, v3(0, 0.6f, 0)), 1);
        peb_draw_lod(D->peb, &D->pose, w, peb_lod_for(wp));
    }
    world_fog_restore();
}

V3 art_head(int seat) {
    ArtSeat* S = &g_art.seat[clampi(seat, 0, SEATS - 1)];
    float h = S->peb ? peb_height(S->peb) : 1.0f;
    return v3_add(S->seat, v3(0, 0.62f * h + 0.22f, 0));
}

u32 art_digest(void) {
    u32 h = s_rng.s;
    for (int i = 0; i < N_SHELL; i++) h = h * 31u + (s_shell[i].on ? 1u : 0u);
    return h ^ (u32)(s_flick * 1000.0f);
}

// slides a point along the line of sight; *k is what keeps a sprite there the same size on screen
static V3 along_sight(V3 p, float toward, float* k) {
    V3 eye = gfx_current_camera()->eye, d = v3_sub(p, eye);
    float len = maxf(v3_len(d), 0.1f);
    *k = maxf(len - toward, 0.1f) / len;
    return v3_add(eye, v3_scale(d, *k));
}

void art_draw_fire_fx(void) {
    V3 o = circ_w(v3(0, 0, 0));
    float size = fire_size(), glow = fire_glow();
    gfx_blend(BLEND_ADD);
    // a haze in the air above and a glow on the wood: light, so nothing cuts it, not even the ground
    gfx_depth(false, false);
    gfx_quads_begin(NULL, 3);
    gfx_quad(v3_add(o, v3(0, 0.9f, 0)), 3.6f * size, 3.0f * size, 0, rgba(255, 110, 50, (u8)clampf(26 * glow, 0, 255)));
    gfx_quad(v3_add(o, v3(0, 0.25f, 0)), 1.9f * size, 1.3f * size, 0, rgba(255, 110, 40, (u8)(70 * s_flick)));
    gfx_quad(v3_add(o, v3(0, 0.35f, 0)), 1.0f * size, 0.9f * size, 0, rgba(255, 170, 80, (u8)(90 * s_flick)));
    gfx_quads_end();
    gfx_depth(true, false);
    // tongues: outer orange, inner gold, a white-hot core, each one breathing on its own. those on
    // the camera's side burn in front of the logs, the rest and the core behind them: a flame at the
    // same depth as a log would be cut off along the line where the two cross
    V3 to_eye = v3_sub(gfx_current_camera()->eye, o);
    for (int layer = 0; layer < 3; layer++) {
        for (int tex = 0; tex < 3; tex++) {
            int n = 0;
            for (int k = 0; k < N_FLAME; k++) if (k % 3 == tex) n++;
            gfx_quads_begin(&s_tx_flame[tex], n);
            for (int k = 0; k < N_FLAME; k++) {
                if (k % 3 != tex) continue;
                float ph = k * 1.7f + layer * 0.9f, t = g_art.t, a0 = k * TAU_F / N_FLAME;
                float a = a0 + 0.4f * sinf(t * 0.7f + ph);
                bool front = layer < 2 && cosf(a0) * to_eye.x + sinf(a0) * to_eye.z > 0;
                float rr = (layer == 0 ? 0.26f : layer == 1 ? 0.15f : 0.06f) * (0.7f + 0.3f * sinf(t * 1.3f + ph));
                // each tongue licks up and collapses on its own beat, with a fast shiver on top
                float lick = 0.5f + 0.5f * sinf(t * (5.0f + (k % 4)) + ph * 2.1f);
                float hgt = (layer == 0 ? 1.30f : layer == 1 ? 1.0f : 0.58f) * size * (0.62f + 0.38f * lick + 0.08f * sinf(t * 23.0f + ph));
                float wid = (layer == 0 ? 0.52f : layer == 1 ? 0.38f : 0.26f) * (0.85f + 0.15f * sinf(t * 6.0f + ph));
                GXColor c = layer == 0 ? rgba(255, 84, 22, 150) : layer == 1 ? rgba(255, 160, 56, 190) : rgba(255, 236, 176, 210);
                if (front) hgt *= 0.7f, c.a = (u8)(c.a * 0.62f);
                float s;
                V3 at = along_sight(v3_add(o, v3(cosf(a) * rr, 0.05f + hgt * 0.5f, sinf(a) * rr)), front ? 0.6f : -0.5f, &s);
                gfx_quad(at, wid * s, hgt * s, 0.18f * sinf(t * 3.1f + ph), c);
            }
            gfx_quads_end();
        }
    }
    // embers
    int live = 0;
    for (int i = 0; i < N_EMBER; i++) live += s_ember[i].life > 0;
    if (live) {
        gfx_quads_begin(NULL, live);
        for (int i = 0; i < N_EMBER; i++) {
            Mote* e = &s_ember[i];
            if (e->life <= 0) continue;
            float u = e->age / e->life;
            float tw = 0.7f + 0.3f * sinf(g_art.t * 17.0f + e->seed * 3);
            GXColor c = color_lerp(rgba(255, 230, 150, 255), rgba(255, 70, 20, 255), smoothstep(0.0f, 0.7f, u));
            c.a = (u8)(255 * (1 - smoothstep(0.6f, 1.0f, u)) * tw);
            gfx_quad(v3_add(o, e->p), e->size, e->size, 0, c);
        }
        gfx_quads_end();
    }
    // spotlights: a warm pool on the sand round whoever has the call or the solo
    int nspot = 0;
    for (int i = 0; i < SEATS; i++) nspot += g_art.seat[i].spot > 0.03f;
    if (nspot) {
        gfx_quads_begin(NULL, nspot * 2);
        for (int i = 0; i < SEATS; i++) {
            ArtSeat* S = &g_art.seat[i];
            if (S->spot <= 0.03f) continue;
            V3 c = circ_w(v3_add(S->seat, v3(0, 0.03f, 0)));
            gfx_quad_ground(c, 1.25f, 1.25f, rgba(255, 220, 170, (u8)(130 * S->spot)));
            gfx_quad(circ_w(v3_add(S->seat, v3(0, 1.6f, 0))), 1.2f, 4.2f, 0, rgba(255, 226, 190, (u8)(34 * S->spot)));
        }
        gfx_quads_end();
    }
    // the skin rings out under each stroke
    int nr = 0;
    for (int i = 0; i < SEATS; i++) nr += g_art.seat[i].on && g_art.seat[i].hit_t < 0.3f;
    if (nr) {
        gfx_quads_begin(&s_tx_ring, nr);
        for (int i = 0; i < SEATS; i++) {
            ArtSeat* S = &g_art.seat[i];
            if (!S->on || S->hit_t >= 0.3f) continue;
            float u = S->hit_t / 0.3f, r = HEAD_R * (0.55f + 0.75f * u) * (1 + 0.08f * (S->drum_sy - 1));
            V3 c = circ_w(v3_add(S->drum, v3(0, DRUM_H * S->drum_sy + 0.004f, 0)));
            gfx_quad_ground(c, r, r, rgba(255, 226, 180, (u8)(200 * (1 - u) * S->hit_pow)));
        }
        gfx_quads_end();
    }
    // lanterns on the pier, far over the water
    if (s_nlantern) {
        gfx_quads_begin(NULL, s_nlantern * 2);
        for (int i = 0; i < s_nlantern; i++) {
            float fl = 0.9f + 0.1f * sinf(g_art.t * (2.1f + 0.3f * (i % 5)) + i);
            gfx_quad(s_lantern[i], 0.5f, 0.5f, 0, rgba(255, 210, 140, (u8)(230 * fl)));
            gfx_quad(s_lantern[i], 2.4f, 2.4f, 0, rgba(255, 160, 80, (u8)(60 * fl)));
        }
        gfx_quads_end();
    }
    // fireworks over the sea
    int nq = 0;
    for (int i = 0; i < N_SHELL; i++) {
        if (!s_shell[i].on) continue;
        nq += s_shell[i].burst ? N_SPARK + 1 : 2;
    }
    if (nq) {
        Mtx view;
        gfx_view_mtx(view);
        gfx_quads_begin(NULL, nq);
        for (int i = 0; i < N_SHELL; i++) {
            Shell* s = &s_shell[i];
            if (!s->on) continue;
            if (!s->burst) {
                gfx_quad(circ_w(s->p), 0.22f, 0.22f, 0, rgba(255, 236, 200, 255));
                gfx_quad(circ_w(v3_sub(s->p, v3_scale(s->v, 0.05f))), 0.14f, 0.5f, 0, rgba(255, 190, 120, 150));
                continue;
            }
            float u = s->t / 2.4f, a = 1 - smoothstep(0.35f, 1.0f, u);
            float glow = 1 - smoothstep(0.0f, 0.3f, u);
            gfx_quad(circ_w(s->s[0].p), 11.0f * (0.5f + u), 11.0f * (0.5f + u), 0, with_alpha(s->c, 0.28f * glow));
            for (int k = 0; k < N_SPARK; k++) {
                // each spark drags a tail along its flight as long as it is quick, then hangs and twinkles
                V3 v = mtx_apply_dir(view, mtx_apply_dir(g_circle, s->s[k].v));
                float sp = sqrtf(v.x * v.x + v.y * v.y), tail = sp * 0.17f * (1 - smoothstep(0.1f, 0.7f, u));
                float tw = lerpf(1, 0.55f + 0.45f * sinf(g_art.t * (31 + k % 7) + k * 1.7f), smoothstep(0.25f, 0.6f, u));
                GXColor c = color_lerp(rgb(255, 250, 240), s->c, smoothstep(0.0f, 0.06f, u));
                c.a = (u8)(255 * a * tw);
                float sz = 0.34f * (1 - 0.35f * u);
                V3 at = circ_w(v3_sub(s->s[k].p, v3_scale(s->s[k].v, tail * 0.5f / maxf(sp, 0.1f))));
                gfx_quad(at, sz + tail, sz * lerpf(1, 0.8f, saturate(tail)), atan2f(v.y, v.x), c);
            }
        }
        gfx_quads_end();
    }
    // smoke: dark, lit orange from below while it is low
    gfx_blend(BLEND_ALPHA);
    int ns = 0;
    for (int i = 0; i < N_SMOKE; i++) ns += s_smoke[i].life > 0;
    if (ns) {
        gfx_quads_begin(NULL, ns);
        for (int i = 0; i < N_SMOKE; i++) {
            Mote* s = &s_smoke[i];
            if (s->life <= 0) continue;
            float u = s->age / s->life;
            float sz = s->size * (1 + 1.6f * u);
            GXColor c = color_lerp(rgb(96, 70, 54), rgb(34, 38, 54), smoothstep(0.0f, 0.4f, u));
            c.a = (u8)(46 * smoothstep(0.0f, 0.15f, u) * (1 - u));
            gfx_quad(v3_add(o, s->p), sz, sz, s->seed + u, c);
        }
        gfx_quads_end();
    }
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
}
