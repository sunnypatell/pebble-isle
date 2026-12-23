// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// beach bocce art: procedural sand (raked bed, wind ripples beyond the ropes), grooves and
// landing craters the balls leave, footprints, driftwood, rope, and engraved resin balls
#include "bocce.h"

#include "../../core/mem.h"
#include "../../core/test.h"
#include "../../core/world.h"

#define BASE_Y_ABOVE 0.055f     // the bed sits this far above the beach so the slope never dips under it

Mtx g_court;
static float s_base_y, s_yaw;
static V3 s_origin, s_light_dir, s_sun_l;

#define SH_MAX   32             // sphere and canopy shadows a frame
#define TAPE_SEG 10
#define RING_N 8

static Texture s_tx_bed, s_tx_ripple, s_tx_grain, s_tx_foot, s_tx_groove, s_tx_crater, s_tx_ring, s_tx_wood, s_tx_ball[5];
static Texture s_tx_shadow, s_tx_tape, s_tx_canvas;
static Mesh *s_m_bed, *s_m_margin, *s_m_foot, *s_m_groove, *s_m_props, *s_m_wood, *s_m_scatter;
static Mesh *s_m_ball[3], *s_m_shadow, *s_m_tape, *s_m_ring, *s_m_case, *s_m_camp, *s_m_canopy, *s_m_obst, *s_m_stake_sh;
static int s_groove_n = -1, s_groove_h = -1, s_sh_n;

V3 cw(V3 l) { return mtx_apply(g_court, l); }
float court_base_y(void) { return s_base_y; }
float court_yaw(void) { return s_yaw; }
V3 wc_dir(V3 d) {
    float c = cosf(s_yaw), s = sinf(s_yaw);
    return v3(c * d.x - s * d.z, d.y, s * d.x + c * d.z);
}
V3 wc(V3 w) { return wc_dir(v3_sub(w, s_origin)); }

static float beach_y(float x, float z) {
    V3 w = cw(v3(x, 0, z));
    return world_island_height(w.x, w.z) - s_base_y;
}

float ground_y_local(float x, float z) {
    float in = minf(minf(x - FIELD_X0, FIELD_X1 - x), minf(z - FIELD_Z0, FIELD_Z1 - z));
    if (in > 1.2f) return court_h(x, z);
    // the margin mesh feathers into the beach over its last meter and never dips under it
    float beach = beach_y(x, z);
    return lerpf(beach, maxf(court_h(x, z), beach), smoothstep(-0.05f, 0.5f, in));
}

// ---------------------------------------------------------------- small helpers

static void trs(Mtx out, V3 p, V3 r, V3 s) {
    Mtx ry, rx, rz, t;
    guMtxRotRad(ry, 'y', r.y);
    guMtxRotRad(rx, 'x', r.x);
    guMtxRotRad(rz, 'z', r.z);
    guMtxConcat(ry, rx, t);
    guMtxConcat(t, rz, out);
    for (int i = 0; i < 3; i++) {
        out[i][0] *= s.x;
        out[i][1] *= s.y;
        out[i][2] *= s.z;
    }
    out[0][3] = p.x;
    out[1][3] = p.y;
    out[2][3] = p.z;
}
static Mtx s_bx;
static f32 (*XF(V3 p, V3 r, V3 s))[4] {
    trs(s_bx, p, r, s);
    return s_bx;
}

static float hash2(int x, int y) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u + 0x51ed27u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xffffff) / 16777216.0f;
}
static float vnoise(float x, float y, int px, int py) {
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    float fx = x - x0, fy = y - y0;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    int xa = ((x0 % px) + px) % px, xb = (xa + 1) % px, ya = ((y0 % py) + py) % py, yb = (ya + 1) % py;
    return lerpf(lerpf(hash2(xa, ya), hash2(xb, ya), fx), lerpf(hash2(xa, yb), hash2(xb, yb), fx), fy);
}
static float fbm(float u, float v, int base, int oct) {
    float s = 0, a = 0.5f, n = 0;
    for (int o = 0; o < oct; o++) {
        int f = base << o;
        s += a * vnoise(u * f, v * f, f, f);
        n += a;
        a *= 0.5f;
    }
    return s / n;
}
static float rnd(u32* s) {
    *s = *s * 1664525u + 1013904223u;
    return (*s >> 8) * (1.0f / 16777216.0f);
}

// ---------------------------------------------------------------- textures

enum { TX_BED, TX_RIPPLE, TX_FOOT, TX_GROOVE, TX_CRATER, TX_RING, TX_WOOD, TX_SHADOW, TX_TAPE, TX_CANVAS, TX_BALL0 };

static float ell(float x, float y, float cx, float cy, float rx, float ry, float rot) {
    float dx = x - cx, dy = y - cy, c = cosf(rot), s = sinf(rot);
    float a = (dx * c + dy * s) / rx, b = (-dx * s + dy * c) / ry;
    return sqrtf(a * a + b * b);
}

// engraved pattern on a ball: distance (radians) from the nearest line of the slot's design
static float ball_line(int kind, V3 d) {
    float best = 9;
    if (kind == 0) {
        static const V3 ax[3] = {{1, 0, 0}, {0, 0.6f, 0.8f}, {0.0f, 0.8f, -0.6f}};
        for (int k = 0; k < 3; k++) best = minf(best, fabsf(asinf(clampf(v3_dot(d, v3_norm(ax[k])), -1, 1))));
    } else if (kind == 1) {
        best = minf(fabsf(asinf(d.y) - 0.42f), fabsf(asinf(d.y) + 0.42f));
        best = minf(best, fabsf(asinf(clampf(d.x, -1, 1))));
    } else if (kind == 2) {
        // a ring of engraved dots round the equator and the poles
        for (int k = 0; k < 10; k++) {
            float a = k * TAU_F / 10, y = (k & 1) ? 0.33f : -0.33f;
            V3 c = v3_norm(v3(sinf(a), y, cosf(a)));
            best = minf(best, acosf(clampf(v3_dot(d, c), -1, 1)) - 0.07f);
        }
        best = maxf(minf(best, acosf(fabsf(d.y)) - 0.12f), 0);
    } else if (kind == 3) {
        V3 a = v3_norm(v3(0.87f, 0.5f, 0)), b = v3_norm(v3(-0.87f, 0.5f, 0));
        best = minf(fabsf(asinf(clampf(v3_dot(d, a), -1, 1))), fabsf(asinf(clampf(v3_dot(d, b), -1, 1))));
        best = minf(best, fabsf(asinf(clampf(d.y, -1, 1))));
    } else {
        best = fabsf(asinf(clampf(d.y, -1, 1)));
    }
    return best;
}

// sand up close: a carpet of jostling grains, each a tiny dome lit from the low sun's side, with
// the odd bright quartz and dark mineral grain. mid-grey is neutral (it multiplies the base x2)
static void make_grain(Texture* t, u8* px) {
    const int N = 128;
    float* H = pi_alloc(sizeof(float) * N * N * 2, 32, "bocce grain");
    float* T = H + N * N;
    for (int i = 0; i < N * N; i++) T[i] = 1;
    u32 s = 0x9a1du;
    for (int k = 0; k < 2700; k++) {
        float cx = rnd(&s) * N, cy = rnd(&s) * N, r = 0.75f + 1.7f * rnd(&s) * rnd(&s), hg = 0.45f + 0.55f * rnd(&s);
        float q = rnd(&s), tint = q < 0.05f ? 1.28f : q < 0.10f ? 0.62f : q < 0.115f ? 0.38f : 0.92f + 0.16f * rnd(&s);
        for (int dy = -3; dy <= 3; dy++)
            for (int dx = -3; dx <= 3; dx++) {
                int x = ((int)cx + dx + N) % N, y = ((int)cy + dy + N) % N;
                float fx = (int)cx + dx + 0.5f - cx, fy = (int)cy + dy + 0.5f - cy, d = sqrtf(fx * fx + fy * fy);
                if (d >= r) continue;
                float h = hg * sqrtf(1 - (d / r) * (d / r));
                if (h > H[y * N + x]) H[y * N + x] = h, T[y * N + x] = tint;
            }
    }
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            float gx = H[y * N + (x + 1) % N] - H[y * N + (x + N - 1) % N], gy = H[((y + 1) % N) * N + x] - H[((y + N - 1) % N) * N + x];
            float l = (0.5f - 0.2f * (gx + gy) + 0.12f * (H[y * N + x] - 0.45f)) * T[y * N + x];
            u8* p = px + (y * N + x) * 4;
            p[0] = p[1] = p[2] = (u8)clampf(l * 255, 0, 255);
            p[3] = 255;
        }
    pi_free(H);
    tex_create_mip(t, N, N, px, GX_TF_RGB565, true, 8);
}

static void make_tex(Texture* t, int w, int h, int kind, u8* px) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float u = (float)x / w, v = (float)y / h;
            float l = 1, a = 1, r = 1, g = 1, b = 1;
            switch (kind) {
                case TX_BED: {
                    // raked and played-on: soft drag lines down the court, mottling and grain
                    float drag = vnoise(u * 48, v * 3, 48, 3);
                    float mott = fbm(u, v, 4, 3);
                    float grain = hash2(x, y);
                    l = 0.9f + 0.05f * (drag - 0.5f) + 0.08f * (mott - 0.5f) + 0.07f * (grain - 0.5f);
                    if (grain > 0.985f) l -= 0.12f;
                    if (grain < 0.01f) l += 0.06f;
                    break;
                }
                case TX_RIPPLE: {
                    // wind ripples: a gentle windward slope, a short steep lee, crests that wander
                    float warp = (fbm(u, v, 3, 3) - 0.5f) * 1.6f + (vnoise(u * 9, v * 2, 9, 2) - 0.5f) * 0.25f;
                    float ph = v * 12 + u * 1.0f + warp;
                    float f = ph - floorf(ph);
                    float prof = f < 0.78f ? f / 0.78f : (1 - f) / 0.22f;
                    float shade = f < 0.78f ? 0.03f : -0.09f;
                    float grain = hash2(x + 300, y);
                    l = 0.86f + 0.07f * prof + shade + 0.07f * (grain - 0.5f) + 0.06f * (fbm(u, v, 8, 2) - 0.5f);
                    if (grain > 0.985f) l -= 0.12f;
                    break;
                }
                case TX_FOOT: {
                    // a bare left foot pressed into dry sand: dark hollow, crumbled bright rim
                    float fx = x + 0.5f, fy = y + 0.5f;
                    float heel = ell(fx, fy, 16, 50, 6.5f, 8.5f, 0), ball = ell(fx, fy, 17.5f, 25, 8.5f, 10.5f, -0.12f);
                    float arch = ell(fx, fy, 12.5f, 38, 4.0f, 9.0f, 0.12f);
                    float d = minf(minf(heel, ball), arch);
                    static const float TX[5][3] = {{22, 9, 3.6f}, {16.5f, 7.5f, 2.6f}, {12.5f, 8.5f, 2.3f}, {9.3f, 10.5f, 2.1f}, {6.8f, 13.5f, 1.9f}};
                    for (int k = 0; k < 5; k++) d = minf(d, ell(fx, fy, TX[k][0], TX[k][1], TX[k][2], TX[k][2] * 1.15f, 0));
                    float inside = 1 - smoothstep(0.75f, 1.0f, d), rim = smoothstep(0.85f, 1.05f, d) * (1 - smoothstep(1.1f, 1.45f, d));
                    float n = hash2(x, y + 77);
                    l = inside > 0.01f ? 0.62f + 0.12f * n : 1.0f;
                    a = maxf(inside * (0.55f + 0.1f * n), rim * 0.45f * (0.6f + 0.6f * n));
                    break;
                }
                case TX_GROOVE: {
                    // across u: crumbled lip, trough, lip. along v the ends feather so segments overlap
                    float c = fabsf(u - 0.5f) * 2;
                    float trough = 1 - smoothstep(0.35f, 0.7f, c), lip = smoothstep(0.55f, 0.75f, c) * (1 - smoothstep(0.85f, 1.0f, c));
                    float ends = smoothstep(0.0f, 0.25f, v) * smoothstep(1.0f, 0.75f, v);
                    float n = hash2(x + 40, y);
                    l = trough > 0.05f ? lerpf(1.0f, 0.62f, trough) : 1.0f;
                    a = maxf(trough * 0.55f, lip * 0.5f) * ends * (0.8f + 0.3f * n);
                    break;
                }
                case TX_CRATER: {
                    float fx = (x + 0.5f) / w * 2 - 1, fy = (y + 0.5f) / h * 2 - 1, d = sqrtf(fx * fx + fy * fy);
                    float n = hash2(x + 9, y + 31), ang = atan2f(fy, fx);
                    float splash = 0.85f + 0.15f * sinf(ang * 7 + 1.3f) + 0.1f * (n - 0.5f);
                    float pit = 1 - smoothstep(0.35f, 0.55f, d), rim = smoothstep(0.42f, 0.58f, d) * (1 - smoothstep(0.62f, 0.95f * splash, d));
                    l = pit > 0.05f ? 0.6f + 0.1f * n : 1.0f;
                    a = maxf(pit * 0.6f, rim * 0.55f);
                    if (d > 0.6f && d < 1.0f && n > 0.93f) a = maxf(a, 0.5f), l = 1.0f;
                    break;
                }
                case TX_RING: {
                    float fx = (x + 0.5f) / w * 2 - 1, fy = (y + 0.5f) / h * 2 - 1, d = sqrtf(fx * fx + fy * fy);
                    a = smoothstep(0.55f, 0.64f, d) * (1 - smoothstep(0.88f, 0.97f, d));
                    break;
                }
                case TX_WOOD: {
                    // sun-bleached driftwood: long open grain, cracks, silver with warm undertone
                    float warp = fbm(u, v, 2, 3) * 1.2f;
                    float gline = 0.5f + 0.5f * sinf((u * 9 + warp) * TAU_F);
                    float crack = smoothstep(0.93f, 0.99f, gline) * smoothstep(0.35f, 0.65f, vnoise(u * 4, v * 6, 4, 6));
                    float fib = vnoise(u * 64, v * 4, 64, 4);
                    l = 0.86f - 0.12f * smoothstep(0.7f, 1.0f, gline) - 0.06f * fib - 0.35f * crack + 0.06f * (fbm(u, v, 3, 2) - 0.5f);
                    r = 1.0f, g = 0.975f, b = 0.94f;
                    break;
                }
                case TX_SHADOW: {
                    // a sphere's shadow: a firm umbra with a short penumbra
                    float fx = (x + 0.5f) / w * 2 - 1, fy = (y + 0.5f) / h * 2 - 1, d = sqrtf(fx * fx + fy * fy);
                    l = 1;
                    a = 1 - smoothstep(0.62f, 1.0f, d);
                    break;
                }
                case TX_TAPE: {
                    // a steel rule's yellow blade: centimetre ticks, longer at five, a number band at ten
                    float cm = u * 10, f = cm - floorf(cm + 0.5f);
                    bool five = fabsf(cm - 5) < 0.6f || cm < 0.6f || cm > 9.4f;
                    float len = five ? 0.55f : 0.32f;
                    bool tick = fabsf(f) < 0.07f && v < len;
                    bool edge = v > 0.9f || v < 0.06f;
                    r = 0.95f, g = 0.78f, b = 0.16f;
                    l = 1.0f - 0.04f * hash2(x, y);
                    if (tick || edge) r = g = b = 0.12f, l = 1;
                    if (u < 0.02f && v > 0.62f && v < 0.82f) r = g = b = 0.12f, l = 1;
                    break;
                }
                case TX_CANVAS: {
                    // woven umbrella canvas: two-tone stripes are in the vertex colours, this is the weave
                    float wv = 0.5f + 0.5f * sinf(x * PI_F) * sinf(y * PI_F);
                    l = 0.93f + 0.05f * wv + 0.03f * (fbm(u, v, 4, 2) - 0.5f);
                    break;
                }
                default: {
                    // equirect ball maps: polished resin, engraved lines
                    int k = kind - TX_BALL0;
                    float th = v * PI_F, ph = u * TAU_F;
                    V3 d = v3(sinf(th) * sinf(ph), cosf(th), sinf(th) * cosf(ph));
                    float dist = ball_line(k, d);
                    float w0 = k == 4 ? 0.02f : 0.028f;
                    float core = 1 - smoothstep(w0 * 0.55f, w0, dist);
                    float lip = smoothstep(w0 * 0.8f, w0 * 1.2f, dist) * (1 - smoothstep(w0 * 1.3f, w0 * 2.0f, dist));
                    l = 1.0f - 0.62f * core + 0.06f * lip - 0.03f * (fbm(u, v, 4, 2) - 0.5f);
                    if (k == 4) l = 1.0f - 0.35f * core - 0.06f * (fbm(u, v, 6, 3) - 0.5f);
                    break;
                }
            }
            u8* p = px + (y * w + x) * 4;
            p[0] = (u8)clampf(l * r * 255, 0, 255);
            p[1] = (u8)clampf(l * g * 255, 0, 255);
            p[2] = (u8)clampf(l * b * 255, 0, 255);
            p[3] = (u8)clampf(a * 255, 0, 255);
        }
    bool alpha = kind == TX_FOOT || kind == TX_GROOVE || kind == TX_CRATER || kind == TX_RING || kind == TX_SHADOW;
    bool repeat = kind == TX_BED || kind == TX_RIPPLE || kind == TX_WOOD || kind == TX_TAPE || kind == TX_CANVAS || kind >= TX_BALL0;
    // the aim ring is seen at a grazing angle: mip levels would blur its thin band away
    tex_create_mip(t, w, h, px, alpha ? GX_TF_RGBA8 : GX_TF_RGB565, repeat, kind == TX_RING ? 1 : 8);
}

// ---------------------------------------------------------------- the sand meshes

static V3 sand_n(float x, float z);

// the island's own recipe: a soft lambert wrap from the shadow tint to the lit tint
static GXColor bake_light(GXColor c, V3 n, float shade) {
    static const float LIT[3] = {255 / 255.0f, 218 / 255.0f, 160 / 255.0f}, SHD[3] = {140 / 255.0f, 138 / 255.0f, 158 / 255.0f};
    float ndl = v3_dot(n, s_light_dir);
    float k = smoothstep(-0.3f, 0.6f, ndl) * lerpf(0.25f, 1.0f, shade);
    float hi = 0.95f + 0.07f * smoothstep(0.6f, 0.95f, ndl) * k;
    return rgba((u8)clampf(c.r * lerpf(SHD[0], LIT[0], k) * hi, 0, 255), (u8)clampf(c.g * lerpf(SHD[1], LIT[1], k) * hi, 0, 255),
                (u8)clampf(c.b * lerpf(SHD[2], LIT[2], k) * hi, 0, 255), c.a);
}

static GXColor sand_col_n(float x, float z, float alpha, V3 n) {
    float wet = court_wet(x, z), path = court_path(x, z);
    GXColor c = rgb(240, 222, 188);
    c = color_lerp(c, rgb(214, 192, 152), path * 0.7f);
    c = color_lerp(c, rgb(176, 154, 120), wet * 0.85f);
    // ambient occlusion along the plank and the log
    float ao = 1 - 0.18f * (1 - smoothstep(0.0f, 0.22f, fabsf(z - FOUL_Z) - 0.08f)) * (fabsf(x) < COURT_HW + 0.3f ? 1.0f : 0.0f);
    ao *= 1 - 0.3f * (1 - smoothstep(0.0f, 0.35f, fabsf(z - LOG_Z) - LOG_R)) * (fabsf(x) < LOG_HX ? 1.0f : 0.0f);
    V3 w = cw(v3(x, 0, z));
    c = color_scale(c, ao);
    c.a = (u8)(saturate(alpha) * 255);
    return bake_light(c, n, world_shade(w.x, w.z));
}

static GXColor sand_col(float x, float z, float alpha) { return sand_col_n(x, z, alpha, sand_n(x, z)); }

static V3 sand_n(float x, float z) {
    float gx, gz;
    court_feel(x, z, &gx, &gz);
    return v3_norm(v3(-gx, 1, -gz));
}

// a grid of sand over [x0,x1]x[z0,z1], added to the mesh being built. feathered: the outer margin
// fades into the beach
static void sand_patch(float x0, float z0, float x1, float z1, int nx, int nz, bool feathered) {
    const float tile = 1.6f;
    u16 base = mb_count();
    for (int j = 0; j <= nz; j++)
        for (int i = 0; i <= nx; i++) {
            float x = x0 + (x1 - x0) * i / nx, z = z0 + (z1 - z0) * j / nz;
            float edge = minf(minf(x - FIELD_X0, FIELD_X1 - x), minf(z - FIELD_Z0, FIELD_Z1 - z));
            float y = court_h(x, z), alpha = 1.0f;
            V3 n = sand_n(x, z);
            if (feathered) {
                // toward its rim it lies on the beach and takes the beach's light: it fades, it never dips under
                const float e = 0.25f;
                float k = smoothstep(0.35f, 1.1f, edge);
                alpha = smoothstep(0.0f, 0.95f, edge);
                y = maxf(y, beach_y(x, z) + 0.012f * (1 - k));
                V3 g = v3(beach_y(x - e, z) - beach_y(x + e, z), 2 * e, beach_y(x, z - e) - beach_y(x, z + e));
                n = v3_norm(v3_lerp(v3_norm(g), n, k));
            }
            mb_vert_uv(v3(x, y, z), n, sand_col_n(x, z, alpha, n), x / tile, z / tile);
        }
    for (int j = 0; j < nz; j++)
        for (int i = 0; i < nx; i++) {
            u16 a = base + j * (nx + 1) + i, d = a + nx + 1;
            mb_quad(a, d, d + 1, a + 1);
        }
}

// the raked bed, and the rippled margin round it: eight patches that share every edge vertex with
// the bed, so no beach shows through between them
static void build_sand(void) {
    static const float X[4] = {FIELD_X0, -COURT_HW, COURT_HW, FIELD_X1}, Z[4] = {FIELD_Z0, FOUL_Z, LOG_Z, FIELD_Z1};
    static const int NX[3] = {4, 15, 4}, NZ[3] = {10, 61, 6};
    mb_begin(0);
    sand_patch(X[1], Z[1], X[2], Z[2], NX[1], NZ[1], false);
    s_m_bed = mb_end();
    mb_begin(0);
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 3; i++)
            if (i != 1 || j != 1) sand_patch(X[i], Z[j], X[i + 1], Z[j + 1], NX[i], NZ[j], true);
    s_m_margin = mb_end();
}

// a flat textured quad lying on the sand, rotated by yaw, slightly lifted to clear it
static void ground_quad(float x, float z, float yaw, float hw, float hl, GXColor c, float lift, bool flip) {
    float s = sinf(yaw), co = cosf(yaw);
    V3 ax = v3(co * hw, 0, -s * hw), az = v3(s * hl, 0, co * hl);
    V3 p[4] = {v3(x - ax.x - az.x, 0, z - ax.z - az.z), v3(x + ax.x - az.x, 0, z + ax.z - az.z),
               v3(x + ax.x + az.x, 0, z + ax.z + az.z), v3(x - ax.x + az.x, 0, z - ax.z + az.z)};
    static const float uv[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    u16 id[4];
    for (int k = 0; k < 4; k++) {
        p[k].y = court_h(p[k].x, p[k].z) + lift;
        id[k] = mb_vert_uv(p[k], sand_n(p[k].x, p[k].z), c, flip ? 1 - uv[k][0] : uv[k][0], uv[k][1]);
    }
    mb_quad(id[0], id[3], id[2], id[1]);
}

static void build_footprints(void) {
    u32 s = 0x5eed1u;
    mb_begin(0);
    // two walkers along the path, both ways, and the scuffed stance behind the throw line
    for (int walker = 0; walker < 3; walker++) {
        float ax = -3.2f, az = 2.65f + walker * 0.18f, bx = 3.2f, bz = 6.35f + walker * 0.12f;
        float dir = walker == 1 ? -1.0f : 1.0f;
        float len = sqrtf((bx - ax) * (bx - ax) + (bz - az) * (bz - az)), yaw = atan2f((bx - ax) * dir, (bz - az) * dir);
        int steps = (int)(len / 0.36f);
        for (int k = 0; k < steps; k++) {
            float t = (k + 0.5f) / steps;
            float x = lerpf(ax, bx, t), z = lerpf(az, bz, t) + 0.25f * sinf(t * 5.0f) + (walker - 1) * 0.12f;
            float side = (k & 1) ? 1.0f : -1.0f;
            float px = x + cosf(yaw) * side * 0.07f, pz = z - sinf(yaw) * side * 0.07f;
            float jit = (rnd(&s) - 0.5f) * 0.25f;
            GXColor c = sand_col(px, pz, (150 + 80 * rnd(&s)) / 255.0f);
            ground_quad(px, pz, yaw + jit, 0.05f, 0.105f, c, 0.004f, side > 0);
        }
    }
    for (int k = 0; k < 16; k++) {
        float x = (rnd(&s) - 0.5f) * 1.1f, z = -0.35f - rnd(&s) * 1.6f, yaw = (rnd(&s) - 0.5f) * 0.9f;
        ground_quad(x, z, yaw, 0.05f, 0.105f, sand_col(x, z, (110 + 90 * rnd(&s)) / 255.0f), 0.004f, k & 1);
    }
    // the waiting spot beside the court
    for (int k = 0; k < 12; k++) {
        float x = 2.4f + rnd(&s) * 0.6f, z = -1.9f + rnd(&s) * 2.2f, yaw = rnd(&s) * TAU_F;
        ground_quad(x, z, yaw, 0.05f, 0.105f, sand_col(x, z, (90 + 90 * rnd(&s)) / 255.0f), 0.004f, k & 1);
    }
    s_m_foot = mb_end();
}

// ---------------------------------------------------------------- props

static void tube(const V3* pts, int n, float r, int seg, GXColor a, GXColor b, float twist) {
    u16 base = mb_count();
    for (int i = 0; i < n; i++) {
        V3 t = v3_norm(v3_sub(pts[i < n - 1 ? i + 1 : i], pts[i > 0 ? i - 1 : i]));
        V3 side = v3_norm(v3_cross(t, v3(0, 1, 0)));
        if (v3_len(side) < 0.5f) side = v3(1, 0, 0);
        V3 up = v3_cross(side, t);
        for (int k = 0; k <= seg; k++) {
            float ang = k * TAU_F / seg;
            V3 nn = v3_add(v3_scale(side, cosf(ang)), v3_scale(up, sinf(ang)));
            float strand = 0.5f + 0.5f * sinf(ang * 3 + i * twist);
            mb_vert(v3_add(pts[i], v3_scale(nn, r)), nn, color_lerp(a, b, strand));
        }
    }
    for (int i = 0; i + 1 < n; i++)
        for (int k = 0; k < seg; k++) {
            u16 p = base + i * (seg + 1) + k, q = p + seg + 1;
            mb_quad(p, q, q + 1, p + 1);
        }
}

static float stake_top(int i) { return 0.2f + 0.02f * (i & 1); }

// a bleached driftwood trunk lying along x: tapering, bowed, gnarled, with end grain
static void log_geo(float hx, float R, V3 c, float bow_amt, float seed) {
    const int NL = 26, SEG = 14;
    u16 base = mb_count();
    for (int i = 0; i < NL; i++) {
        float t = (float)i / (NL - 1), x = c.x + lerpf(-hx, hx, t), bow, rr;
        log_shape(hx, R, bow_amt, seed, x - c.x, &bow, &rr);
        float yc = c.y + R * 0.15f * sinf(t * 4.0f + seed);
        for (int k = 0; k <= SEG; k++) {
            float a = k * TAU_F / SEG, wob = 1 + 0.06f * sinf(a * 3 + t * 9 + seed) + 0.03f * sinf(a * 7 - t * 17);
            V3 n = v3(0, sinf(a), cosf(a));
            V3 p = v3(x, yc + n.y * rr * wob, c.z + bow + n.z * rr * wob);
            GXColor col = color_scale(rgb(214, 206, 192), 0.92f + 0.1f * sinf(a * 2 + t * 11));
            mb_vert_uv(p, n, col, k / (float)SEG, t * hx * 2.5f);
        }
    }
    for (int i = 0; i + 1 < NL; i++)
        for (int k = 0; k < SEG; k++) {
            u16 p = base + i * (SEG + 1) + k, q = p + SEG + 1;
            mb_quad(p, q, q + 1, p + 1);
        }
    for (int e = 0; e < 2; e++) {
        float t = (float)e, x = c.x + (e ? hx : -hx), yc = c.y + R * 0.15f * sinf(t * 4.0f + seed), bow, rr;
        log_shape(hx, R, bow_amt, seed, x - c.x, &bow, &rr);
        Mtx m;
        trs(m, v3(x, yc, c.z + bow), v3(0, 0, e ? -PI_F * 0.5f : PI_F * 0.5f), v3(R * 0.55f, 1, R * 0.55f));
        mb_disc(m, 12, rgb(226, 214, 190));
    }
}

static void build_props(void) {
    u32 s = 0xb0cceu;
    mb_begin(0);
    // side ropes on stakes, sagging between them
    enum { NST = 7 };
    for (int side = -1; side <= 1; side += 2) {
        float x = side * (COURT_HW + 0.02f);
        V3 pts[NST * 6];
        int np = 0;
        for (int i = 0; i < NST; i++) {
            float z = lerpf(FOUL_Z, LOG_Z - 0.25f, (float)i / (NST - 1));
            float top = court_h(x, z) + stake_top(i) - 0.025f;
            if (i > 0) {
                float zp = lerpf(FOUL_Z, LOG_Z - 0.25f, (float)(i - 1) / (NST - 1)), tp = court_h(x, zp) + stake_top(i - 1) - 0.025f;
                for (int k = 1; k < 6; k++) {
                    float t = k / 6.0f;
                    pts[np++] = v3(x, lerpf(tp, top, t) - 0.055f * sinf(t * PI_F), lerpf(zp, z, t));
                }
            }
            pts[np++] = v3(x, top, z);
        }
        tube(pts, np, 0.0085f, 6, rgb(196, 168, 116), rgb(150, 124, 82), 2.2f);
    }
    // the bed's long edges: a slight lip of raked sand under the ropes
    s_m_props = mb_end();

    // driftwood: the backstop log, the throw plank, the stakes and the ball tray
    mb_begin(0);
    log_geo(LOG_HX, LOG_R, v3(0, court_h(0, LOG_Z) + LOG_R * 0.72f, LOG_Z), LOG_BOW, LOG_SEED);
    // the throw plank, sunk flush with the sand
    {
        float w = COURT_HW + 0.2f, y = court_h(0, FOUL_Z) + 0.012f;
        mb_rounded_box(XF(v3(0, y - 0.01f, FOUL_Z), v3(0, 0.004f, 0), v3(1, 1, 1)), v3(w * 2, 0.035f, 0.13f), 0.012f, 2, rgb(206, 194, 172));
    }
    // stakes
    for (int side = -1; side <= 1; side += 2)
        for (int i = 0; i < 7; i++) {
            float x = side * (COURT_HW + 0.02f), z = lerpf(FOUL_Z, LOG_Z - 0.25f, i / 6.0f);
            float h = stake_top(i) + 0.03f, y = court_h(x, z);
            float tilt = (rnd(&s) - 0.5f) * 0.12f, tw = rnd(&s) * TAU_F;
            mb_box(XF(v3(x, y + h * 0.5f - 0.04f, z), v3(tilt, tw, tilt * 0.5f), v3(0.045f, h + 0.08f, 0.045f)),
                   color_scale(rgb(168, 146, 116), 0.9f + 0.15f * rnd(&s)));
        }
    // a low tray that holds the balls still to throw
    {
        V3 c = v3(2.45f, court_h(2.45f, -0.9f), -0.9f);
        GXColor wd = rgb(188, 172, 146);
        mb_box(XF(v3(c.x, c.y + 0.012f, c.z), v3(0, -0.15f, 0), v3(0.34f, 0.022f, 0.62f)), wd);
        for (int k = -1; k <= 1; k += 2) {
            mb_box(XF(v3(c.x + k * 0.16f * cosf(0.15f), c.y + 0.045f, c.z + k * 0.16f * sinf(0.15f)), v3(0, -0.15f, 0), v3(0.024f, 0.07f, 0.64f)), wd);
            mb_box(XF(v3(c.x - k * 0.31f * sinf(0.15f), c.y + 0.04f, c.z + k * 0.31f * cosf(0.15f)), v3(0, -0.15f, 0), v3(0.34f, 0.06f, 0.024f)), wd);
        }
    }
    s_m_wood = mb_end();

    // pebbles and shells in the loose sand around the court, never on it
    mb_begin(0);
    int placed = 0;
    for (int tries = 0; tries < 400 && placed < 46; tries++) {
        float x = lerpf(FIELD_X0 + 0.5f, FIELD_X1 - 0.5f, rnd(&s)), z = lerpf(FIELD_Z0 + 0.6f, FIELD_Z1 - 0.6f, rnd(&s));
        if (fabsf(x) < COURT_HW + 0.18f && z > FOUL_Z - 0.4f && z < LOG_Z + 0.3f) continue;
        if (x > 2.0f && z > -2.2f && z < 0.4f) continue;   // the tray and the waiting spot
        float y = court_h(x, z);
        int kind = rnd(&s) < 0.62f ? 0 : 1;
        if (kind == 0) {
            float r = 0.012f + 0.03f * rnd(&s) * rnd(&s);
            static const GXColor PC[5] = {{150, 144, 136, 255}, {176, 168, 152, 255}, {118, 112, 108, 255}, {196, 182, 160, 255}, {98, 94, 92, 255}};
            mb_sphere(XF(v3(x, y + r * 0.25f, z), v3(rnd(&s) * 0.4f, rnd(&s) * TAU_F, 0), v3(r * (1 + rnd(&s) * 0.5f), r * 0.5f, r)), 6, 4,
                      PC[(int)(rnd(&s) * 5) % 5]);
        } else {
            // a cockle shell: ribbed fan, lying cup-down or cup-up
            float r = 0.02f + 0.018f * rnd(&s), yaw = rnd(&s) * TAU_F;
            GXColor sc = color_lerp(rgb(240, 226, 206), rgb(226, 170, 140), rnd(&s) * 0.6f);
            u16 base = mb_count();
            const int RB = 9;
            V3 n0 = v3(0, 1, 0);
            u16 hinge = mb_vert(v3(x, y + 0.003f, z), n0, color_scale(sc, 0.85f));
            for (int k = 0; k <= RB; k++) {
                float a = (k / (float)RB - 0.5f) * 2.3f + yaw;
                float rr = r * (0.92f + 0.08f * ((k & 1) ? 1 : 0));
                V3 p = v3(x + sinf(a) * rr, y + 0.012f * (1 - 0.3f * ((k & 1) ? 1 : 0)), z + cosf(a) * rr);
                mb_vert(p, v3_norm(v3(sinf(a) * 0.4f, 1, cosf(a) * 0.4f)), (k & 1) ? color_scale(sc, 0.86f) : sc);
            }
            for (int k = 0; k < RB; k++) mb_tri(hinge, base + 1 + k, base + 2 + k);
        }
        placed++;
    }
    // a couple of bleached twigs
    for (int k = 0; k < 3; k++) {
        float x = k == 0 ? 2.6f : k == 1 ? -2.7f : 2.4f, z = k == 0 ? 3.2f : k == 1 ? 9.5f : 13.0f;
        float yaw = rnd(&s) * TAU_F, len = 0.25f + 0.2f * rnd(&s);
        V3 pts[4];
        for (int i = 0; i < 4; i++) {
            float t = i / 3.0f;
            float px = x + sinf(yaw) * len * t, pz = z + cosf(yaw) * len * t + 0.03f * sinf(t * 5);
            pts[i] = v3(px, court_h(px, pz) + 0.008f, pz);
        }
        tube(pts, 4, 0.009f, 5, rgb(208, 198, 180), rgb(180, 170, 152), 1.0f);
    }
    s_m_scatter = mb_end();
}

// the stakes' long shadows, solid at the foot and soft at the tip. the sun never moves in a match
static void build_stake_shadows(void) {
    float hl = maxf(sqrtf(s_sun_l.x * s_sun_l.x + s_sun_l.z * s_sun_l.z), 0.01f);
    V3 dir = v3(s_sun_l.x / hl, 0, s_sun_l.z / hl), side = v3(dir.z * 0.03f, 0, -dir.x * 0.03f);
    mb_begin(0);
    for (int i = 0; i < 14; i++) {
        V3 a = v3((i & 1 ? 1 : -1) * (COURT_HW + 0.02f), 0, lerpf(FOUL_Z, LOG_Z - 0.25f, (i >> 1) / 6.0f));
        V3 b = v3_add(a, v3_scale(dir, (stake_top(i >> 1) + 0.03f) * hl / -s_sun_l.y));
        V3 q[4] = {v3_sub(a, side), v3_add(a, side), v3_add(b, side), v3_sub(b, side)};
        u16 id[4];
        for (int k = 0; k < 4; k++) {
            q[k].y = court_h(q[k].x, q[k].z) + 0.0045f;
            id[k] = mb_vert_uv(q[k], v3(0, 1, 0), rgba(58, 46, 44, 120), k == 0 || k == 3 ? 0 : 1, k < 2 ? 0.5f : 1.0f);
        }
        mb_quad(id[0], id[3], id[2], id[1]);
    }
    s_m_stake_sh = mb_end();
}

static Mesh* build_ball_mesh(int SU, int SV) {
    mb_begin(0);
    for (int j = 0; j <= SV; j++)
        for (int i = 0; i <= SU; i++) {
            float th = j * PI_F / SV, ph = i * TAU_F / SU;
            V3 d = v3(sinf(th) * sinf(ph), cosf(th), sinf(th) * cosf(ph));
            mb_vert_uv(d, d, WHITE, (float)i / SU, (float)j / SV);
        }
    for (int j = 0; j < SV; j++)
        for (int i = 0; i < SU; i++) {
            u16 a = j * (SU + 1) + i, b = a + 1, c = a + SU + 2, d = a + SU + 1;
            // the pole rows are fans, not slivers
            if (j == 0) mb_tri(a, d, c);
            else if (j == SV - 1) mb_tri(a, c, b);
            else mb_quad(a, d, c, b);
        }
    return mb_end();
}

// quads rewritten every frame: positions and colours, uvs fixed
static Mesh* build_dyn_quads(int n, bool tile_u) {
    mb_begin(0);
    for (int i = 0; i < n; i++) {
        static const float uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        u16 id[4];
        for (int k = 0; k < 4; k++)
            id[k] = mb_vert_uv(v3(i * 0.001f, -5, (float)k), v3(0, 1, 0), rgba(255, 255, 255, 0), tile_u ? (float)(i + uv[k][0]) : uv[k][0], uv[k][1]);
        mb_quad(id[0], id[3], id[2], id[1]);
    }
    Mesh* m = mb_end();
    m->radius = 0;
    return m;
}

// the beach camp along the land side: umbrella poles, towels, a cool box, a slate on an easel
static const struct { float x, z, tilt, yaw; GXColor a, b; } UMB[3] = {
    {4.15f, 4.4f, 0.12f, 0.6f, {238, 230, 214, 255}, {196, 98, 74, 255}},
    {4.45f, 8.6f, -0.1f, 2.2f, {238, 230, 214, 255}, {58, 128, 136, 255}},
    {4.05f, 12.4f, 0.08f, 4.1f, {238, 230, 214, 255}, {214, 160, 72, 255}},
};

static V3 umb_top(int i) {
    float y = ground_y_local(UMB[i].x, UMB[i].z);
    return v3(UMB[i].x - sinf(UMB[i].tilt) * 2.05f, y + 2.05f * cosf(UMB[i].tilt), UMB[i].z);
}

static void build_camp(void) {
    u32 s = 0xca3eu;
    mb_begin(0);
    for (int i = 0; i < 3; i++) {
        float y = ground_y_local(UMB[i].x, UMB[i].z);
        // a pale ash pole leaning toward the court, sunk into the sand
        mb_cylinder(XF(v3(UMB[i].x, y - 0.15f, UMB[i].z), v3(0, 0, UMB[i].tilt), v3(0.022f, 2.25f, 0.022f)), 8, false, rgb(214, 204, 186));
    }
    // striped towels on the sand in front of the umbrellas
    static const struct { float x, z, yaw; GXColor a, b; } TW[4] = {
        {3.75f, 5.3f, 0.25f, {232, 224, 206, 255}, {64, 112, 150, 255}},
        {4.05f, 7.3f, -0.18f, {236, 214, 170, 255}, {178, 84, 70, 255}},
        {3.8f, 9.6f, 0.12f, {226, 230, 222, 255}, {76, 132, 112, 255}},
        {3.7f, 11.2f, -0.3f, {240, 232, 214, 255}, {210, 150, 64, 255}},
    };
    for (int t = 0; t < 4; t++) {
        const int NS = 7;
        float hw = 0.42f, hl = 0.85f, c = cosf(TW[t].yaw), sn = sinf(TW[t].yaw);
        for (int k = 0; k < NS; k++) {
            float z0 = -hl + 2 * hl * k / NS, z1 = -hl + 2 * hl * (k + 1) / NS;
            GXColor col = (k & 1) ? TW[t].b : TW[t].a;
            V3 p[4] = {v3(-hw, 0, z0), v3(hw, 0, z0), v3(hw, 0, z1), v3(-hw, 0, z1)};
            u16 id[4];
            for (int q = 0; q < 4; q++) {
                float x = TW[t].x + p[q].x * c + p[q].z * sn, z = TW[t].z - p[q].x * sn + p[q].z * c;
                // the cloth sags into the sand and ruckles a little
                float y = ground_y_local(x, z) + 0.008f + 0.006f * sinf(x * 11 + z * 7);
                id[q] = mb_vert(v3(x, y, z), v3(0, 1, 0), col);
            }
            mb_quad(id[0], id[3], id[2], id[1]);
        }
    }
    // a cool box and a slate on an easel beside the waiting players
    {
        float x = 3.35f, z = -1.2f, y = ground_y_local(x, z);
        mb_rounded_box(XF(v3(x, y + 0.17f, z), v3(0, 0.3f, 0), v3(1, 1, 1)), v3(0.52f, 0.34f, 0.34f), 0.04f, 2, rgb(70, 128, 150));
        mb_rounded_box(XF(v3(x, y + 0.355f, z), v3(0, 0.3f, 0), v3(1, 1, 1)), v3(0.54f, 0.05f, 0.36f), 0.02f, 2, rgb(236, 236, 230));
    }
    {
        float x = 2.95f, z = -2.25f, y = ground_y_local(x, z), yaw = -0.55f;
        GXColor wd = rgb(176, 150, 112);
        for (int k = -1; k <= 1; k += 2)
            mb_box(XF(v3(x + cosf(yaw) * k * 0.26f, y + 0.6f, z - sinf(yaw) * k * 0.26f), v3(-0.18f, yaw, 0), v3(0.035f, 1.25f, 0.035f)), wd);
        mb_box(XF(v3(x + sinf(yaw) * 0.25f, y + 0.55f, z + cosf(yaw) * 0.25f), v3(0.35f, yaw, 0), v3(0.035f, 1.1f, 0.035f)), wd);
        // the board: dark slate in a pale frame, faint chalk ghosts of old games
        mb_rounded_box(XF(v3(x - sinf(yaw) * 0.04f, y + 0.82f, z - cosf(yaw) * 0.04f), v3(-0.18f, yaw, 0), v3(1, 1, 1)), v3(0.66f, 0.5f, 0.04f), 0.012f, 1,
                       rgb(196, 176, 140));
        mb_rounded_box(XF(v3(x - sinf(yaw) * 0.065f, y + 0.82f, z - cosf(yaw) * 0.065f), v3(-0.18f, yaw, 0), v3(1, 1, 1)), v3(0.58f, 0.42f, 0.01f), 0.004f,
                       1, rgb(52, 58, 60));
        for (int k = 0; k < 9; k++) {
            float u = (rnd(&s) - 0.5f) * 0.46f, v = (rnd(&s) - 0.5f) * 0.3f;
            V3 c = v3(x - sinf(yaw) * 0.072f + cosf(yaw) * u, y + 0.82f + v * cosf(0.18f), z - cosf(yaw) * 0.072f - sinf(yaw) * u);
            mb_box(XF(c, v3(-0.18f, yaw, (rnd(&s) - 0.5f) * 0.5f), v3(0.012f, 0.06f + 0.03f * rnd(&s), 0.003f)), rgb(214, 214, 206));
        }
    }
    s_m_camp = mb_end();
    // the canopies: sixteen panels, alternating colours, a scalloped hem
    mb_begin(0);
    for (int i = 0; i < 3; i++) {
        V3 top = umb_top(i);
        const int P = 16;
        float R = 1.05f, drop = 0.32f;
        u16 apex = mb_vert_uv(v3(top.x, top.y + 0.04f, top.z), v3(0, 1, 0), WHITE, 0.5f, 0);
        for (int k = 0; k < P; k++) {
            float a0 = (k + UMB[i].yaw) * TAU_F / P, a1 = (k + 1 + UMB[i].yaw) * TAU_F / P, am = (a0 + a1) * 0.5f;
            GXColor col = (k & 1) ? UMB[i].b : UMB[i].a;
            V3 r0 = v3(top.x + sinf(a0) * R, top.y - drop, top.z + cosf(a0) * R);
            V3 r1 = v3(top.x + sinf(a1) * R, top.y - drop, top.z + cosf(a1) * R);
            V3 rm = v3(top.x + sinf(am) * R * 0.97f, top.y - drop - 0.05f, top.z + cosf(am) * R * 0.97f);
            V3 n0 = v3_norm(v3(sinf(a0) * 0.35f, 1, cosf(a0) * 0.35f)), n1 = v3_norm(v3(sinf(a1) * 0.35f, 1, cosf(a1) * 0.35f));
            u16 c0 = mb_vert_uv(v3(top.x, top.y + 0.04f, top.z), v3(0, 1, 0), col, 0.5f, 0);
            u16 v0 = mb_vert_uv(r0, n0, col, 0, 4), v1 = mb_vert_uv(r1, n1, col, 1, 4), vm = mb_vert_uv(rm, v3_norm(v3_add(n0, n1)), col, 0.5f, 4.2f);
            mb_tri(c0, vm, v0);
            mb_tri(c0, v1, vm);
            // underside, darker
            // the low sun glows through the canvas: the underside reads lit, just a shade deeper
            GXColor u = color_scale(col, 0.8f);
            u16 c1 = mb_vert_uv(v3(top.x, top.y + 0.02f, top.z), v3(0, 1, 0), u, 0.5f, 0);
            u16 w0 = mb_vert_uv(r0, n0, u, 0, 4), w1 = mb_vert_uv(r1, n1, u, 1, 4), wm = mb_vert_uv(rm, v3_norm(v3_add(n0, n1)), u, 0.5f, 4.2f);
            mb_tri(c1, w0, wm);
            mb_tri(c1, wm, w1);
        }
        (void)apex;
        mb_sphere(XF(v3(top.x, top.y + 0.07f, top.z), v3(0, 0, 0), v3(0.035f, 0.035f, 0.035f)), 8, 5, rgb(214, 204, 186));
    }
    s_m_canopy = mb_end();
}

static void build_tape(void) {
    s_m_tape = build_dyn_quads(2 * TAPE_SEG, true);
    s_m_ring = build_dyn_quads(RING_N * RING_N, true);
    // the tape's case: a palm-sized yellow drum with a dark grip band and a steel hook end
    mb_begin(0);
    mb_rounded_box(XF(v3(0, 0.032f, 0), v3(0, 0, 0), v3(1, 1, 1)), v3(0.07f, 0.064f, 0.03f), 0.014f, 3, rgb(236, 190, 40));
    mb_rounded_box(XF(v3(0, 0.032f, 0), v3(0, 0, 0), v3(1, 1, 1)), v3(0.074f, 0.03f, 0.032f), 0.008f, 2, rgb(40, 42, 46));
    mb_rounded_box(XF(v3(0.04f, 0.006f, 0), v3(0, 0, 0), v3(1, 1, 1)), v3(0.012f, 0.008f, 0.018f), 0.002f, 1, rgb(190, 194, 200));
    s_m_case = mb_end();
}

void art_init(void) {
    V3 sp = world_spot(SPOT_BEACH);
    s_base_y = sp.y + BASE_Y_ABOVE;
    s_yaw = PI_F;
    s_origin = v3(sp.x + 6.6f, s_base_y, sp.z + 7.3f);
    mtx_trs(g_court, s_origin, s_yaw, v3(1, 1, 1));
    V3 sun;
    gfx_sun_get(&sun, NULL, NULL);
    s_light_dir = wc_dir(v3_scale(v3_norm(sun), -1));
    s_sun_l = wc_dir(v3_norm(sun));
    // a low sun never lays a shadow out to infinity
    if (s_sun_l.y > -0.2f) s_sun_l = v3_norm(v3(s_sun_l.x, -0.2f, s_sun_l.z));
    u8* px = pi_alloc(128 * 128 * 4, 32, "bocce tex scratch");
    make_tex(&s_tx_bed, 128, 128, TX_BED, px);
    make_tex(&s_tx_ripple, 128, 128, TX_RIPPLE, px);
    make_grain(&s_tx_grain, px);
    make_tex(&s_tx_foot, 32, 64, TX_FOOT, px);
    make_tex(&s_tx_groove, 32, 16, TX_GROOVE, px);
    make_tex(&s_tx_crater, 32, 32, TX_CRATER, px);
    make_tex(&s_tx_ring, 64, 64, TX_RING, px);
    make_tex(&s_tx_wood, 64, 128, TX_WOOD, px);
    make_tex(&s_tx_shadow, 64, 64, TX_SHADOW, px);
    make_tex(&s_tx_tape, 128, 16, TX_TAPE, px);
    make_tex(&s_tx_canvas, 32, 32, TX_CANVAS, px);
    for (int k = 0; k < 5; k++) make_tex(&s_tx_ball[k], 128, 64, TX_BALL0 + k, px);
    pi_free(px);
    build_sand();
    build_footprints();
    s_m_scatter = NULL;
    build_props();
    build_stake_shadows();
    s_m_ball[0] = build_ball_mesh(22, 14);
    s_m_ball[1] = build_ball_mesh(14, 9);
    s_m_ball[2] = build_ball_mesh(8, 6);
    s_m_groove = build_dyn_quads(MAX_GROOVE, false);
    s_groove_n = s_groove_h = -1;
    s_m_shadow = build_dyn_quads(SH_MAX, false);
    build_camp();
    build_tape();
    // a loose length of driftwood the ladder lays across the court, built around its own centre
    mb_begin(0);
    log_geo(OBST_HX, OBST_R, v3(0, 0, 0), OBST_BOW, OBST_SEED);
    s_m_obst = mb_end();
    test_log("bocce art: tris bed=%u margin=%u foot=%u props=%u wood=%u scatter=%u camp=%u canopy=%u groove=%u ball=%u/%u/%u", (unsigned)s_m_bed->ntris,
             (unsigned)s_m_margin->ntris, (unsigned)s_m_foot->ntris, (unsigned)s_m_props->ntris, (unsigned)s_m_wood->ntris, (unsigned)s_m_scatter->ntris,
             (unsigned)s_m_camp->ntris, (unsigned)s_m_canopy->ntris, (unsigned)s_m_groove->ntris, (unsigned)s_m_ball[0]->ntris, (unsigned)s_m_ball[1]->ntris,
             (unsigned)s_m_ball[2]->ntris);
}

void art_free(void) {
    Mesh** ms[] = {&s_m_bed, &s_m_margin, &s_m_foot, &s_m_groove, &s_m_props, &s_m_wood, &s_m_scatter, &s_m_ball[0], &s_m_ball[1], &s_m_ball[2],
                   &s_m_shadow, &s_m_tape, &s_m_ring, &s_m_case, &s_m_camp, &s_m_canopy, &s_m_obst, &s_m_stake_sh};
    for (int i = 0; i < ARRAY_LEN(ms); i++) {
        mesh_free(*ms[i]);
        *ms[i] = NULL;
    }
    Texture* ts[] = {&s_tx_bed, &s_tx_ripple, &s_tx_grain, &s_tx_foot, &s_tx_groove, &s_tx_crater, &s_tx_ring, &s_tx_wood, &s_tx_shadow, &s_tx_tape, &s_tx_canvas};
    for (int i = 0; i < ARRAY_LEN(ts); i++) tex_free(ts[i]);
    for (int k = 0; k < 5; k++) tex_free(&s_tx_ball[k]);
}

// ---------------------------------------------------------------- dynamic decals

static void groove_upload(void) {
    Mesh* m = s_m_groove;
    if (!m || !m->pos) return;
    int n = g_ph.ngroove;
    // only the slots written since the last upload, unless the sand was raked flat
    int from = 0, count = MAX_GROOVE;
    if (n >= s_groove_n && s_groove_h >= 0) {
        from = s_groove_h;
        count = (g_ph.groove_head - s_groove_h + MAX_GROOVE) % MAX_GROOVE;
        if (count == 0 && n != s_groove_n) count = MAX_GROOVE;
    }
    for (int step = 0; step < count; step++) {
        int i = (from + step) % MAX_GROOVE;
        f32* p = m->pos + i * 12;
        u8* c = m->clr + i * 16;
        if (i >= n) {
            for (int k = 0; k < 4; k++) p[k * 3 + 1] = -5, c[k * 4 + 3] = 0;
            continue;
        }
        const Groove* g = &g_ph.groove[i];
        float hw = (g->owner == 4 ? JACK_R : BALL_R) * 0.95f, hl = g->len * 0.5f + 0.03f;
        float s = sinf(g->yaw), co = cosf(g->yaw);
        V3 ax = v3(co * hw, 0, -s * hw), az = v3(s * hl, 0, co * hl);
        V3 q[4] = {v3(g->p.x - ax.x - az.x, 0, g->p.z - ax.z - az.z), v3(g->p.x + ax.x - az.x, 0, g->p.z + ax.z - az.z),
                   v3(g->p.x + ax.x + az.x, 0, g->p.z + ax.z + az.z), v3(g->p.x - ax.x + az.x, 0, g->p.z - ax.z + az.z)};
        for (int k = 0; k < 4; k++) {
            p[k * 3] = q[k].x;
            p[k * 3 + 1] = court_h(q[k].x, q[k].z) + 0.003f;
            p[k * 3 + 2] = q[k].z;
            GXColor sc = sand_col(q[k].x, q[k].z, g->depth);
            c[k * 4] = sc.r, c[k * 4 + 1] = sc.g, c[k * 4 + 2] = sc.b, c[k * 4 + 3] = sc.a;
        }
    }
    DCFlushRange(m->pos, m->nverts * 12);
    DCFlushRange(m->clr, m->nverts * 4);
    GX_InvVtxCache();
}

void art_update(void) {
    for (int i = 0; i < MAX_MARKS; i++) g_ph.mark[i].age += DT;
}

// ---------------------------------------------------------------- drawing

static void draw_local_tex(const Mesh* m, const Texture* t, const Texture* detail, float ds, GXColor tint, bool lit) {
    if (detail) gfx_draw_tex2(m, g_court, t, detail, ds, tint, lit);
    else gfx_draw_tex(m, g_court, t, tint, lit);
}

void art_draw_bed(void) {
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
    draw_local_tex(s_m_bed, &s_tx_bed, &s_tx_grain, 13, WHITE, false);
}

void art_draw_court(void) {
    if (g_ph.ngroove != s_groove_n || g_ph.groove_head != s_groove_h) {
        groove_upload();
        s_groove_n = g_ph.ngroove;
        s_groove_h = g_ph.groove_head;
    }
    gfx_blend(BLEND_ALPHA);
    draw_local_tex(s_m_margin, &s_tx_ripple, &s_tx_grain, 13, WHITE, false);
    gfx_blend(BLEND_OFF);
    gfx_draw_soft(s_m_props, g_court, WHITE);
    gfx_draw_soft(s_m_scatter, g_court, WHITE);
    gfx_draw_soft(s_m_camp, g_court, WHITE);
    draw_local_tex(s_m_canopy, &s_tx_canvas, NULL, 1, WHITE, true);
    gfx_gloss(0.12f);
    draw_local_tex(s_m_wood, &s_tx_wood, NULL, 1, WHITE, true);
    if (g_ph.log[1].on) {
        Mtx l, w;
        trs(l, v3(g_ph.log[1].x, g_ph.log[1].y, g_ph.log[1].z), v3(0, 0, 0), v3(1, 1, 1));
        mtx_mul(w, g_court, l);
        gfx_draw_tex(s_m_obst, w, &s_tx_wood, WHITE, true);
    }
    gfx_gloss(0);
    // decals pressed into the sand
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    draw_local_tex(s_m_foot, &s_tx_foot, NULL, 1, WHITE, false);
    draw_local_tex(s_m_stake_sh, &s_tx_shadow, NULL, 1, WHITE, false);
    if (g_ph.ngroove) draw_local_tex(s_m_groove, &s_tx_groove, NULL, 1, WHITE, false);
    int nm = 0;
    for (int i = 0; i < MAX_MARKS; i++) nm += g_ph.mark[i].r > 0;
    if (nm) {
        gfx_quads_begin(&s_tx_crater, nm);
        for (int i = 0; i < MAX_MARKS; i++) {
            const Mark* m = &g_ph.mark[i];
            if (m->r <= 0) continue;
            V3 p = cw(v3(m->p.x, m->p.y + 0.004f, m->p.z));
            GXColor c = sand_col(m->p.x, m->p.z, 1);
            gfx_quad_ground(p, m->r * 1.25f, m->r * 1.25f, c);
        }
        gfx_quads_end();
    }
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

static int tex_for(int owner) { return owner < 0 ? 4 : owner & 3; }

static GXColor ball_tint(int owner) {
    if (owner < 0) return rgb(250, 246, 234);
    // resin: a touch deeper than the ui colours, so the highlight has room
    return color_scale(PLAYER_COLORS[owner & 3], 0.88f);
}

// detail follows the ball's size on screen: a 12 cm ball is a handful of pixels most of the time
static const Mesh* ball_lod(V3 world, float r) {
    const Camera* c = gfx_current_camera();
    if (!c) return s_m_ball[1];
    float d = maxf(v3_dist(world, c->eye), 0.05f);
    float px = r * (UI_H * 0.5f) / tanf(c->fovy * PI_F / 360.0f) / d;
    return px > 26 ? s_m_ball[0] : px > 8 ? s_m_ball[1] : s_m_ball[2];
}

static void draw_ball_mtx(int owner, Mtx local, float alpha) {
    Mtx w;
    mtx_mul(w, g_court, local);
    V3 wp = v3(w[0][3], w[1][3], w[2][3]);
    float r = sqrtf(local[0][0] * local[0][0] + local[1][0] * local[1][0] + local[2][0] * local[2][0]);
    GXColor t = ball_tint(owner);
    if (alpha < 0.99f) {
        gfx_blend(BLEND_ALPHA);
        t = with_alpha(t, alpha);
    }
    gfx_draw_tex(ball_lod(wp, r), w, &s_tx_ball[tex_for(owner)], t, true);
    if (alpha < 0.99f) gfx_blend(BLEND_OFF);
}

// ---------------------------------------------------------------- shadows

// a sphere lit by the low sun throws an ellipse: r across the sun, r / sin(elevation) along it
void art_shadow_begin(void) { s_sh_n = 0; }

void art_shadow_add(V3 c, float r, float strength) {
    Mesh* m = s_m_shadow;
    if (!m || s_sh_n >= SH_MAX || strength <= 0.01f) return;
    V3 L = s_sun_l;
    float gy = ground_y_local(c.x, c.z);
    float t = maxf(0, c.y - gy) / -L.y;
    V3 sc = v3_add(c, v3_scale(L, t));
    gy = ground_y_local(sc.x, sc.z);
    t = maxf(0, c.y - gy) / -L.y;
    sc = v3_add(c, v3_scale(L, t));
    float hl = sqrtf(L.x * L.x + L.z * L.z);
    V3 h = hl > 1e-4f ? v3(L.x / hl, 0, L.z / hl) : v3(0, 0, 1), s = v3(h.z, 0, -h.x);
    float along = r / maxf(-L.y, 0.2f), across = r;
    V3 ax = v3_scale(s, across * 1.08f), az = v3_scale(h, along * 1.08f);
    V3 q[4] = {v3_sub(v3_sub(sc, ax), az), v3_sub(v3_add(sc, ax), az), v3_add(v3_add(sc, ax), az), v3_add(v3_sub(sc, ax), az)};
    f32* p = m->pos + s_sh_n * 12;
    u8* cl = m->clr + s_sh_n * 16;
    // a shadow lifted high above the sand spreads and softens
    float lift = maxf(0, c.y - r - gy);
    u8 a = (u8)(clampf(strength * (1 - smoothstep(0.0f, 1.2f, lift) * 0.6f), 0, 1) * 255);
    for (int k = 0; k < 4; k++) {
        p[k * 3] = q[k].x;
        p[k * 3 + 1] = ground_y_local(q[k].x, q[k].z) + 0.0035f;
        p[k * 3 + 2] = q[k].z;
        cl[k * 4] = 58, cl[k * 4 + 1] = 46, cl[k * 4 + 2] = 44, cl[k * 4 + 3] = a;
    }
    s_sh_n++;
}

void art_shadow_flush(void) {
    Mesh* m = s_m_shadow;
    if (!m) return;
    for (int i = s_sh_n; i < SH_MAX; i++) {
        f32* p = m->pos + i * 12;
        u8* cl = m->clr + i * 16;
        for (int k = 0; k < 4; k++) p[k * 3 + 1] = -5, cl[k * 4 + 3] = 0;
    }
    DCFlushRange(m->pos, m->nverts * 12);
    DCFlushRange(m->clr, m->nverts * 4);
    GX_InvVtxCache();
    if (!s_sh_n) return;
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_draw_tex(m, g_court, &s_tx_shadow, WHITE, false);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

// ---------------------------------------------------------------- balls

void art_draw_balls(void) {
    gfx_gloss(0.85f);
    for (int i = 0; i < g_ph.nball; i++) {
        const Ball* b = &g_ph.ball[i];
        if (!b->live) continue;
        Mtx l;
        ball_rot(b, l);
        draw_ball_mtx(b->owner, l, 1);
    }
    gfx_gloss(0);
    // contact occlusion where each ball presses into the sand
    int n = 0;
    for (int i = 0; i < g_ph.nball; i++) n += g_ph.ball[i].live;
    if (!n) return;
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_quads_begin(&g_tex_dot, n);
    for (int i = 0; i < g_ph.nball; i++) {
        const Ball* b = &g_ph.ball[i];
        if (!b->live) continue;
        float gy = court_h(b->p.x, b->p.z), above = b->p.y - b->r - gy;
        float a = 0.5f * (1 - smoothstep(0.0f, 0.12f, above));
        gfx_quad_ground(cw(v3(b->p.x, gy + 0.003f, b->p.z)), b->r * 0.9f, b->r * 0.9f, rgba(56, 40, 28, (u8)(a * 255)));
    }
    gfx_quads_end();
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

void art_draw_ball_at(int owner, V3 p, float spin_t, float scale) {
    Mtx l;
    float r = (owner < 0 ? JACK_R : BALL_R) * scale;
    trs(l, p, v3(0.3f, spin_t, 0.2f), v3(r, r, r));
    gfx_gloss(0.85f);
    draw_ball_mtx(owner, l, 1);
    gfx_gloss(0);
}

// ---------------------------------------------------------------- the measuring tape

static void tape_strip(int slot, V3 a, V3 b) {
    Mesh* m = s_m_tape;
    V3 d = v3_sub(b, a);
    float len = sqrtf(d.x * d.x + d.z * d.z);
    V3 dir = len > 1e-4f ? v3(d.x / len, 0, d.z / len) : v3(0, 0, 1), side = v3(dir.z * 0.0085f, 0, -dir.x * 0.0085f);
    for (int s = 0; s < TAPE_SEG; s++) {
        float t0 = (float)s / TAPE_SEG, t1 = (float)(s + 1) / TAPE_SEG;
        V3 p0 = v3_add(a, v3_scale(dir, len * t0)), p1 = v3_add(a, v3_scale(dir, len * t1));
        V3 q[4] = {v3_sub(p0, side), v3_add(p0, side), v3_add(p1, side), v3_sub(p1, side)};
        int qi = slot * TAPE_SEG + s;
        f32* p = m->pos + qi * 12;
        u8* c = m->clr + qi * 16;
        // a blade lying on sand barely touches it: lift it over the bumps, sag between
        float sag = 0.006f * sinf(PI_F * (t0 + t1) * 0.5f);
        for (int k = 0; k < 4; k++) {
            p[k * 3] = q[k].x;
            p[k * 3 + 1] = court_h(q[k].x, q[k].z) + 0.012f - sag * 0.5f;
            p[k * 3 + 2] = q[k].z;
            c[k * 4] = c[k * 4 + 1] = c[k * 4 + 2] = 255;
            c[k * 4 + 3] = 255;
        }
    }
    // the uvs run one texture repeat per 10 cm: rescale the u of this strip's quads
    for (int s = 0; s < TAPE_SEG; s++) {
        int qi = slot * TAPE_SEG + s;
        f32* uv = m->uv + qi * 8;
        float u0 = len * s / TAPE_SEG / 0.1f, u1 = len * (s + 1) / TAPE_SEG / 0.1f;
        uv[0] = u0, uv[1] = 0, uv[2] = u0, uv[3] = 1, uv[4] = u1, uv[5] = 1, uv[6] = u1, uv[7] = 0;
    }
}

void art_draw_tape(int a, int b, float t) {
    Mesh* m = s_m_tape;
    if (!m || !m->uv || t <= 0 || !g_ph.ball[0].live) return;
    const Ball* j = &g_ph.ball[0];
    int ids[2] = {a, b};
    for (int k = 0; k < 2; k++) {
        int i = ids[k];
        float u = ease_out_cubic(saturate(t * 1.6f - k * 0.9f));
        if (i <= 0 || !g_ph.ball[i].live || u <= 0) {
            for (int s = 0; s < TAPE_SEG; s++) {
                f32* p = m->pos + (k * TAPE_SEG + s) * 12;
                u8* c = m->clr + (k * TAPE_SEG + s) * 16;
                for (int q = 0; q < 4; q++) p[q * 3 + 1] = -5, c[q * 4 + 3] = 0;
            }
            continue;
        }
        const Ball* B = &g_ph.ball[i];
        V3 dir = v3_norm(v3(B->p.x - j->p.x, 0, B->p.z - j->p.z));
        V3 from = v3_add(j->p, v3_scale(dir, j->r * 0.4f));
        V3 to = v3_sub(B->p, v3_scale(dir, B->r * 0.95f));
        tape_strip(k, from, v3_lerp(from, to, u));
    }
    DCFlushRange(m->pos, m->nverts * 12);
    DCFlushRange(m->clr, m->nverts * 4);
    DCFlushRange(m->uv, m->nverts * 8);
    GX_InvVtxCache();
    // unlit: under so low a sun a blade lying flat would shade to brown
    gfx_cull(GX_CULL_NONE);
    gfx_draw_tex(m, g_court, &s_tx_tape, rgb(255, 236, 210), false);
    gfx_cull(GX_CULL_BACK);
    // the case rides out with the first blade and rests beside the ball
    int i = ids[0] > 0 ? ids[0] : ids[1];
    if (i > 0 && g_ph.ball[i].live) {
        const Ball* B = &g_ph.ball[i];
        V3 dir = v3_norm(v3(B->p.x - j->p.x, 0, B->p.z - j->p.z));
        float u = ease_out_cubic(saturate(t * 1.6f));
        V3 at = v3_lerp(j->p, v3_sub(B->p, v3_scale(dir, B->r + 0.05f)), u);
        V3 side = v3(dir.z, 0, -dir.x);
        at = v3_add(at, v3_scale(side, 0.05f));
        Mtx l, w;
        trs(l, v3(at.x, court_h(at.x, at.z) - 0.002f, at.z), v3(0, atan2f(dir.x, dir.z) + PI_F * 0.5f, 0), v3(1, 1, 1));
        mtx_mul(w, g_court, l);
        gfx_gloss(0.4f);
        gfx_draw(s_m_case, w, WHITE);
        gfx_gloss(0);
        art_shadow_add(v3(at.x, court_h(at.x, at.z) + 0.03f, at.z), 0.035f, 0.4f);
    }
}

// ---------------------------------------------------------------- ground marks for the aim and the ladder

void art_ground_ring(V3 c, float r, GXColor col) {
    Mesh* m = s_m_ring;
    if (!m || !m->uv) return;
    // the ring texture's band sits at 0.76 of the patch's half size; the patch lies on the slope
    float half = r / 0.76f;
    for (int i = 0; i < RING_N * RING_N; i++) {
        for (int k = 0; k < 4; k++) {
            float u = (float)(i % RING_N + (k >> 1)) / RING_N, w = (float)(i / RING_N + ((k ^ (k >> 1)) & 1)) / RING_N;
            f32* p = m->pos + (i * 4 + k) * 3;
            p[0] = c.x + (u * 2 - 1) * half;
            p[2] = c.z + (w * 2 - 1) * half;
            p[1] = court_h(p[0], p[2]) + 0.011f;
            m->uv[(i * 4 + k) * 2] = u;
            m->uv[(i * 4 + k) * 2 + 1] = w;
        }
    }
    memset(m->clr, 255, m->nverts * 4);
    DCFlushRange(m->pos, m->nverts * 12);
    DCFlushRange(m->clr, m->nverts * 4);
    DCFlushRange(m->uv, m->nverts * 8);
    GX_InvVtxCache();
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_cull(GX_CULL_NONE);
    gfx_draw_tex(m, g_court, &s_tx_ring, col, false);
    gfx_cull(GX_CULL_BACK);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

void art_ground_box(float x0, float z0, float x1, float z1, GXColor col) {
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    int n = 0;
    float per = 0.07f;
    int nx = (int)((x1 - x0) / per), nz = (int)((z1 - z0) / per);
    n = 2 * (nx + nz);
    gfx_quads_begin(&g_tex_dot, n);
    for (int k = 0; k < nx; k++) {
        float x = x0 + (k + 0.5f) * (x1 - x0) / nx;
        gfx_quad_ground(cw(v3(x, court_h(x, z0) + 0.01f, z0)), 0.014f, 0.014f, col);
        gfx_quad_ground(cw(v3(x, court_h(x, z1) + 0.01f, z1)), 0.014f, 0.014f, col);
    }
    for (int k = 0; k < nz; k++) {
        float z = z0 + (k + 0.5f) * (z1 - z0) / nz;
        gfx_quad_ground(cw(v3(x0, court_h(x0, z) + 0.01f, z)), 0.014f, 0.014f, col);
        gfx_quad_ground(cw(v3(x1, court_h(x1, z) + 0.01f, z)), 0.014f, 0.014f, col);
    }
    gfx_quads_end();
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

void art_reticle(V3 aim, V3 bounce, V3 release, GXColor col, float pulse, float alpha) {
    if (alpha <= 0.01f) return;
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    // a dotted ground line under the flight only, then the bounce tick and the target ring
    float fl = v3_dist_xz(release, bounce);
    int ndots = clampi((int)(fl / 0.22f), 0, 40);
    if (ndots) {
        gfx_quads_begin(&g_tex_dot, ndots);
        for (int k = 0; k < ndots; k++) {
            float t = (k + 0.5f) / ndots;
            float x = lerpf(release.x, bounce.x, t), z = lerpf(release.z, bounce.z, t);
            gfx_quad_ground(cw(v3(x, court_h(x, z) + 0.008f, z)), 0.018f, 0.018f, with_alpha(WHITE, alpha * 0.55f * t));
        }
        gfx_quads_end();
    }
    float rr = 0.34f + 0.03f * pulse;
    V3 a = cw(v3(aim.x, court_h(aim.x, aim.z) + 0.012f, aim.z));
    // a soft pool of the player's colour inside the ring keeps it readable down the court
    gfx_quads_begin(&g_tex_dot, 2);
    gfx_quad_ground(v3(a.x, a.y - 0.001f, a.z), rr * 0.95f, rr * 0.95f, with_alpha(col, alpha * 0.3f));
    gfx_quad_ground(v3(a.x, a.y + 0.002f, a.z), 0.05f, 0.05f, with_alpha(col, alpha));
    gfx_quads_end();
    gfx_quads_begin(&s_tx_ring, 3);
    float br = 0.11f;
    gfx_quad_ground(cw(v3(bounce.x, court_h(bounce.x, bounce.z) + 0.01f, bounce.z)), br, br, with_alpha(WHITE, alpha * 0.9f));
    gfx_quad_ground(a, rr + 0.025f, rr + 0.025f, rgba(20, 24, 30, (u8)(alpha * 80)));
    gfx_quad_ground(a, rr, rr, with_alpha(color_lerp(col, WHITE, 0.3f), alpha));
    gfx_quads_end();
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

// the small white jack vanishes at nine metres: a faint halo keeps it findable from the line
void art_jack_halo(float alpha) {
    const Ball* j = &g_ph.ball[0];
    if (!j->live || alpha <= 0.01f) return;
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_quads_begin(&s_tx_ring, 1);
    gfx_quad_ground(cw(v3(j->p.x, court_h(j->p.x, j->p.z) + 0.01f, j->p.z)), 0.11f, 0.11f, rgba(255, 252, 240, (u8)(alpha * 150)));
    gfx_quads_end();
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}
