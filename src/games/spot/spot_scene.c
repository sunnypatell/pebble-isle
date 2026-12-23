// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// venue dressing (carousel, dance floor, track, lanterns, beach gear), crowd drawing with
// hover rims and silhouettes. meshes are built once in spot_scene_init
#include "spot_internal.h"
#include "../../core/draw2d.h"
#include "../../core/fx.h"

#include <stdlib.h>

static Mesh *s_ring, *s_disc, *s_carousel, *s_horse, *s_umbrella, *s_umbrella_cream, *s_towel, *s_tube, *s_tile, *s_cone, *s_pole, *s_bulb, *s_beam,
    *s_track, *s_box, *s_table, *s_planter, *s_blooms, *s_hat[2], *s_hat_stand[2];
static Mesh *s_stall, *s_awning;

// procedural textures for the staging props: grit for clay, slate floor tiles, painted plank risers
// and striped beach towels, plus the fine detail laid over them. generated once at init
static Texture s_tex_grit, s_tex_fine, s_tex_tile, s_tex_plank, s_tex_stripe;
static bool s_tex_ready;
static u8 s_texbuf[64 * 64 * 4];

static float hash2(int x, int y) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return ((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}

static float vnoise(float x, float y, int period) {
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    float fx = x - x0, fy = y - y0;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    int x1 = (x0 + 1) % period, y1 = (y0 + 1) % period;
    x0 %= period; y0 %= period;
    float a = hash2(x0, y0), b = hash2(x1, y0), c = hash2(x0, y1), d = hash2(x1, y1);
    return lerpf(lerpf(a, b, fx), lerpf(c, d, fx), fy);
}

static void put(int x, int y, float r, float g, float b) {
    u8* p = s_texbuf + (y * 64 + x) * 4;
    p[0] = (u8)clampf(r, 0, 255); p[1] = (u8)clampf(g, 0, 255); p[2] = (u8)clampf(b, 0, 255); p[3] = 255;
}

static void build_textures(void) {
    // grit: near-white with fine speckle, multiplies vertex colours
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float n = 0.6f * vnoise(x / 8.0f, y / 8.0f, 8) + 0.4f * hash2(x, y);
            float v = 222 + 33 * n;
            put(x, y, v, v, v);
        }
    tex_create(&s_tex_grit, 64, 64, s_texbuf, GX_TF_RGB565, true, true);
    // the detail layer is multiplied by two: it has to centre on mid grey or it bleaches what is under it
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float v = 128 + 34 * (0.6f * vnoise(x / 8.0f, y / 8.0f, 8) + 0.4f * hash2(x, y) - 0.5f);
            put(x, y, v, v, v);
        }
    tex_create_mip(&s_tex_fine, 64, 64, s_texbuf, GX_TF_RGB565, true, 4);
    // slate floor tile with a grout edge and a soft bevel
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            int e = x < y ? x : y, f = (63 - x) < (63 - y) ? 63 - x : 63 - y;
            float n = vnoise(x / 6.0f, y / 6.0f, 64 / 6) * 10;
            float v = 200 + n;
            if (e < 3) v += 30;
            if (f < 3) v -= 40;
            if (x < 1 || y < 1 || x > 62 || y > 62) v = 110;
            put(x, y, v, v, v * 1.03f);
        }
    tex_create(&s_tex_tile, 64, 64, s_texbuf, GX_TF_RGB565, true, true);
    // painted planks running horizontally
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float grain = vnoise(x / 16.0f, y / 2.0f, 4) * 14;
            float v = 236 + grain - ((y % 16) < 1 ? 46 : 0) - ((y % 16) == 15 ? 14 : 0);
            put(x, y, v, v * 0.985f, v * 0.96f);
        }
    tex_create(&s_tex_plank, 64, 64, s_texbuf, GX_TF_RGB565, true, true);
    // towel stripes: two tones of the tint plus a white band
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            int band = (y / 8) % 4;
            float v = band == 1 ? 255 : band == 3 ? 150 : 208;
            v -= 6 * hash2(x, y);
            put(x, y, v, v, v);
        }
    tex_create(&s_tex_stripe, 64, 64, s_texbuf, GX_TF_RGB565, true, true);
    s_tex_ready = true;
}


// box with per-face uvs (planks run along x), unit size centred on the origin
static void uv_box(float u_scale) {
    static const float F[6][4][3] = {
        {{-0.5f, -0.5f, 0.5f}, {0.5f, -0.5f, 0.5f}, {0.5f, 0.5f, 0.5f}, {-0.5f, 0.5f, 0.5f}},
        {{0.5f, -0.5f, -0.5f}, {-0.5f, -0.5f, -0.5f}, {-0.5f, 0.5f, -0.5f}, {0.5f, 0.5f, -0.5f}},
        {{-0.5f, 0.5f, 0.5f}, {0.5f, 0.5f, 0.5f}, {0.5f, 0.5f, -0.5f}, {-0.5f, 0.5f, -0.5f}},
        {{0.5f, -0.5f, 0.5f}, {0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, -0.5f}, {0.5f, 0.5f, 0.5f}},
        {{-0.5f, -0.5f, -0.5f}, {-0.5f, -0.5f, 0.5f}, {-0.5f, 0.5f, 0.5f}, {-0.5f, 0.5f, -0.5f}},
        {{-0.5f, -0.5f, -0.5f}, {0.5f, -0.5f, -0.5f}, {0.5f, -0.5f, 0.5f}, {-0.5f, -0.5f, 0.5f}}};
    static const float N[6][3] = {{0, 0, 1}, {0, 0, -1}, {0, 1, 0}, {1, 0, 0}, {-1, 0, 0}, {0, -1, 0}};
    static const float UV[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    for (int f = 0; f < 6; f++) {
        u16 i[4];
        for (int k = 0; k < 4; k++)
            i[k] = mb_vert_uv(v3(F[f][k][0], F[f][k][1], F[f][k][2]), v3(N[f][0], N[f][1], N[f][2]), WHITE,
                              UV[k][0] * u_scale, UV[k][1] + 0.01f);
        mb_quad(i[0], i[1], i[2], i[3]);
    }
}

// flat quad on y = 0 with uvs, x/z in -0.5..0.5
static void uv_quad(float us, float vs) {
    V3 n = v3(0, 1, 0);
    u16 a = mb_vert_uv(v3(-0.5f, 0, 0.5f), n, WHITE, 0, vs);
    u16 b = mb_vert_uv(v3(0.5f, 0, 0.5f), n, WHITE, us, vs);
    u16 c = mb_vert_uv(v3(0.5f, 0, -0.5f), n, WHITE, us, 0.001f);
    u16 d = mb_vert_uv(v3(-0.5f, 0, -0.5f), n, WHITE, 0.001f, 0.001f);
    mb_quad(a, b, c, d);
}

// flat strip round the jogging loop between two lane offsets, y-up, at the origin
static void track_strip(float in, float out, GXColor c, float y) {
    const int seg = 112;
    static Round flat;   // zeroed: the loop laid out round the origin, unturned
    V3 n = v3(0, 1, 0);
    u16 base = mb_count();
    for (int i = 0; i <= seg; i++) {
        float yaw, s = (float)i / seg;
        V3 a = spot_track_point(&flat, s, in, &yaw), b = spot_track_point(&flat, s, out, &yaw);
        mb_vert_uv(v3(a.x, y, a.z), n, c, i * 0.28f, 0.01f);
        mb_vert_uv(v3(b.x, y, b.z), n, c, i * 0.28f, (out - in) * 0.9f);
    }
    for (int i = 0; i < seg; i++) {
        u16 a = base + i * 2;
        mb_tri(a, a + 1, a + 3);
        mb_tri(a, a + 3, a + 2);
    }
}

static void part_ell(V3 c, float pitch, V3 rad, int su, int sv, GXColor col) {
    Mtx m;
    mtx_trs_local(m, c, v3(pitch, 0, 0), rad);
    mb_sphere(m, su, sv, col);
}
static void part_box(V3 c, V3 size, GXColor col) {
    Mtx m;
    mtx_trs(m, c, 0, size);
    mb_box(m, col);
}
static void part_post(V3 c, float r, float h, int seg, GXColor col) {
    Mtx m;
    mtx_trs(m, c, 0, v3(r, h, r));
    mb_cylinder(m, seg, true, col);
}
// a tapered limb from a to b
static void part_limb(V3 a, V3 b, float r, GXColor col) {
    V3 d = v3_sub(b, a), z = v3_norm(d), x = v3_norm(v3_cross(fabsf(z.y) > 0.9f ? v3(1, 0, 0) : v3(0, 1, 0), z)), y = v3_cross(z, x);
    Mtx m = {{x.x * r, d.x, y.x * r, a.x}, {x.y * r, d.y, y.y * r, a.y}, {x.z * r, d.z, y.z * r, a.z}};
    mb_cylinder(m, 5, false, col);
}

// a carved carousel horse at the gallop, its pole at the origin, running toward +z. the saddle top is
// 0.8 above the platform
static void build_horse(void) {
    const GXColor coat = rgb(232, 224, 208), dark = rgb(120, 84, 58), hoof = rgb(70, 52, 42), cloth = rgb(40, 96, 122), leather = rgb(150, 66, 46), brass = rgb(206, 168, 92);
    part_ell(v3(0, 0.6f, -0.1f), 0, v3(0.115f, 0.135f, 0.33f), 8, 5, coat);
    part_ell(v3(0, 0.62f, 0.12f), 0, v3(0.112f, 0.15f, 0.14f), 7, 4, coat);
    part_ell(v3(0, 0.62f, -0.33f), 0, v3(0.12f, 0.148f, 0.14f), 7, 4, coat);
    part_ell(v3(0, 0.84f, 0.25f), 0.5f, v3(0.06f, 0.24f, 0.09f), 6, 4, coat);
    part_ell(v3(0, 1.03f, 0.42f), 0.6f, v3(0.052f, 0.062f, 0.14f), 6, 4, coat);
    part_ell(v3(0, 0.95f, 0.52f), 0.6f, v3(0.042f, 0.046f, 0.06f), 5, 3, coat);
    part_ell(v3(0, 0.9f, 0.16f), 0.5f, v3(0.024f, 0.24f, 0.06f), 5, 3, dark);
    part_ell(v3(0, 0.5f, -0.5f), 0.55f, v3(0.035f, 0.2f, 0.05f), 5, 3, dark);
    part_ell(v3(0, 1.06f, 0.36f), 0.6f, v3(0.057f, 0.02f, 0.07f), 5, 2, leather);
    for (int s = -1; s <= 1; s += 2) {
        V3 fh = v3(s * 0.07f, 0.54f, 0.16f), fk = v3(s * 0.075f, 0.38f, 0.33f), ff = v3(s * 0.075f, 0.22f, 0.2f);
        V3 rh = v3(s * 0.075f, 0.54f, -0.36f), rk = v3(s * 0.08f, 0.34f, -0.4f), rf = v3(s * 0.08f, 0.14f, -0.56f);
        part_limb(fh, fk, 0.045f, coat);
        part_limb(fk, ff, 0.03f, coat);
        part_limb(rh, rk, 0.052f, coat);
        part_limb(rk, rf, 0.032f, coat);
        part_ell(ff, 0.4f, v3(0.036f, 0.03f, 0.045f), 5, 2, hoof);
        part_ell(rf, 0.6f, v3(0.036f, 0.03f, 0.045f), 5, 2, hoof);
        Mtx m;
        mtx_trs_local(m, v3(s * 0.03f, 1.08f, 0.33f), v3(-0.2f, 0, -s * 0.2f), v3(0.018f, 0.07f, 0.018f));
        mb_cone(m, 4, false, coat);
        part_ell(v3(s * 0.05f, 1.045f, 0.43f), 0, v3(0.01f, 0.014f, 0.014f), 4, 2, rgb(28, 24, 24));
    }
    part_ell(v3(0, 0.62f, -0.2f), 0, v3(0.128f, 0.15f, 0.15f), 8, 4, cloth);
    part_ell(v3(0, 0.755f, -0.2f), 0, v3(0.11f, 0.045f, 0.15f), 7, 3, leather);
    part_ell(v3(0, 0.79f, -0.33f), 0, v3(0.085f, 0.05f, 0.03f), 6, 2, leather);
    part_ell(v3(0, 0.64f, 0.18f), 0, v3(0.118f, 0.035f, 0.13f), 7, 2, brass);
}

// the two hats that turn up in lost and found, each on a turned wooden head. the hat takes its
// owner's colour, the stand and the trim do not
static void build_hats(void) {
    const GXColor wood = rgb(214, 176, 130), dark = rgb(150, 108, 74);
    Mtx m;
    for (int k = 0; k < 2; k++) {
        mb_begin(0);
        mtx_trs(m, v3(0, 0.36f, 0), 0, k ? v3(0.142f, 0.15f, 0.148f) : v3(0.14f, 0.128f, 0.15f));
        mb_hemisphere(m, 20, 7, WHITE);
        if (k) {
            mtx_trs(m, v3(0, 0.365f, 0), 0, v3(1, 1.5f, 1.04f));
            mb_torus(m, 0.137f, 0.02f, 24, 6, rgb(206, 206, 206));
        } else {
            // the bill: a flat tongue out over the brow
            V3 n = v3(0, 1, 0);
            for (int side = 0; side < 2; side++) {
                u16 base = mb_count();
                for (int i = 0; i <= 10; i++) {
                    float a = -1.15f + 2.3f * i / 10, x = sinf(a), z = cosf(a), drop = 0.03f * x * x;
                    mb_vert(v3(x * 0.136f, 0.372f - side * 0.012f, z * 0.146f), side ? v3(0, -1, 0) : n, rgb(222, 222, 222));
                    mb_vert(v3(x * 0.142f, 0.36f - side * 0.012f - drop, z * 0.146f + 0.125f * powf(z, 0.7f)), side ? v3(0, -1, 0) : n, rgb(200, 200, 200));
                }
                for (int i = 0; i < 10; i++) {
                    u16 a = base + i * 2;
                    if (side) mb_quad(a, a + 2, a + 3, a + 1);
                    else mb_quad(a, a + 1, a + 3, a + 2);
                }
            }
            part_ell(v3(0, 0.49f, 0), 0, v3(0.016f, 0.01f, 0.016f), 6, 3, rgb(210, 210, 210));
        }
        s_hat[k] = mb_end();
        mb_begin(0);
        part_post(v3(0, 0, 0), 0.12f, 0.025f, 18, dark);
        part_post(v3(0, 0.025f, 0), 0.026f, 0.2f, 10, wood);
        part_ell(v3(0, 0.33f, 0.004f), 0, v3(0.118f, 0.145f, 0.126f), 18, 12, wood);
        if (k) part_ell(v3(0, 0.535f, 0), 0, v3(0.042f, 0.042f, 0.042f), 10, 7, rgb(240, 240, 236));
        s_hat_stand[k] = mb_end();
    }
}

// a side table with a cloth over it
static void build_table(void) {
    const GXColor wood = rgb(186, 138, 94), leg = rgb(140, 100, 70), cloth = rgb(244, 238, 224), band = rgb(52, 108, 158);
    for (int k = 0; k < 4; k++) part_box(v3((k & 1 ? 1 : -1) * 0.56f, 0.35f, (k & 2 ? 1 : -1) * 0.24f), v3(0.06f, 0.7f, 0.06f), leg);
    part_box(v3(0, 0.72f, 0), v3(1.3f, 0.05f, 0.64f), wood);
    // the cloth hangs down the front and over both ends
    part_box(v3(0, 0.75f, 0), v3(1.06f, 0.014f, 0.66f), cloth);
    part_box(v3(0, 0.55f, 0.327f), v3(1.06f, 0.41f, 0.012f), cloth);
    part_box(v3(0, 0.4f, 0.334f), v3(1.06f, 0.05f, 0.01f), band);
    part_box(v3(0, 0.4f, -0.327f), v3(1.06f, 0.71f - 0.02f, 0.012f), cloth);
}

// a wooden planter for the paved square
static const float PLANT[7][4] = {{-0.3f, 0.02f, 0.13f, 0.15f}, {-0.14f, -0.05f, 0.15f, 0.2f}, {0.02f, 0.04f, 0.16f, 0.22f}, {0.18f, -0.04f, 0.15f, 0.19f}, {0.32f, 0.03f, 0.12f, 0.15f}, {-0.2f, 0.1f, 0.11f, 0.12f}, {0.12f, 0.11f, 0.11f, 0.12f}};
static void build_planter(void) {
    const GXColor wood = rgb(150, 104, 68), trim = rgb(110, 74, 50);
    part_box(v3(0, 0.2f, 0), v3(0.86f, 0.36f, 0.4f), wood);
    part_box(v3(0, 0.37f, 0), v3(0.94f, 0.06f, 0.48f), trim);
    part_box(v3(0, 0.04f, 0), v3(0.9f, 0.08f, 0.44f), trim);
    for (int k = -1; k <= 1; k++) part_box(v3(k * 0.29f, 0.2f, 0.202f), v3(0.02f, 0.3f, 0.01f), trim);
    for (int k = 0; k < 7; k++) part_ell(v3(PLANT[k][0], 0.42f, PLANT[k][1]), 0, v3(PLANT[k][2], PLANT[k][3], PLANT[k][2]), 6, 4, k & 1 ? rgb(74, 122, 62) : rgb(92, 142, 70));
}
// blossoms on the leaves, in the planter's own colour
static void build_blooms(void) {
    for (int k = 0; k < 14; k++) {
        const float* p = PLANT[k % 7];
        float a = k * 2.4f, up = k < 7 ? 0.92f : 0.66f, out = sqrtf(1 - up * up);
        part_ell(v3(p[0] + sinf(a) * out * p[2], 0.42f + up * p[3], p[1] + cosf(a) * out * p[2]), 0, v3(0.045f, 0.034f, 0.045f), 5, 2, WHITE);
    }
}

typedef enum { DECO_UMBRELLA, DECO_TOWEL, DECO_LANTERN, DECO_BUOY, DECO_FLOWER, DECO_CONE, DECO_PLANTER, DECO_STALL } DecoKind;
typedef struct { u8 kind; V3 pos; float yaw; GXColor c; } Deco;
static Deco s_deco[24];
static int s_ndeco;

static const GXColor SIL_COLOR = {38, 26, 64, 255};

static void striped_cone(V3 base, float r, float h, int seg, GXColor a, GXColor b) {
    for (int i = 0; i < seg; i++) {
        float a0 = TAU_F * i / seg, a1 = TAU_F * (i + 1) / seg;
        V3 p0 = v3(base.x + sinf(a0) * r, base.y, base.z + cosf(a0) * r);
        V3 p1 = v3(base.x + sinf(a1) * r, base.y, base.z + cosf(a1) * r);
        V3 ap = v3(base.x, base.y + h, base.z);
        V3 n = v3_norm(v3_cross(v3_sub(p1, ap), v3_sub(p0, ap)));
        if (n.y < 0) n = v3_scale(n, -1);
        GXColor c = (i & 1) ? a : b;
        u16 i0 = mb_vert(p0, n, c), i1 = mb_vert(p1, n, c), i2 = mb_vert(ap, n, c);
        mb_tri(i0, i1, i2);
        // underside so it reads from below
        V3 dn = v3(0, -1, 0);
        u16 j0 = mb_vert(p0, dn, color_scale(c, 0.8f)), j1 = mb_vert(p1, dn, color_scale(c, 0.8f)), j2 = mb_vert(v3(base.x, base.y + h * 0.3f, base.z), dn, color_scale(c, 0.8f));
        mb_tri(j1, j0, j2);
    }
}

void spot_scene_init(void) {
    Mtx m;
    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(1, 0.2f, 1));
    mb_torus(m, 1.0f, 0.055f, 32, 6, WHITE);
    s_ring = mb_end();

    mb_begin(0);
    mb_disc(NULL, 28, WHITE);
    s_disc = mb_end();

    // carousel: platform, skirt, brass poles, striped canopy and a finial
    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(3.0f, CAROUSEL_TOP, 3.0f));
    mb_cylinder(m, 40, true, rgb(188, 146, 104));
    mtx_trs(m, v3(0, 0, 0), 0, v3(3.05f, 0.3f, 3.05f));
    mb_cylinder(m, 40, false, rgb(40, 92, 120));
    // a brass edge and an inlaid ring on the boards
    mtx_trs(m, v3(0, CAROUSEL_TOP - 0.03f, 0), 0, v3(1, 1, 1));
    mb_torus(m, 3.02f, 0.045f, 40, 4, rgb(214, 178, 106));
    for (int k = 0; k < 2; k++) {
        float r0 = k ? 1.62f : 2.78f, r1 = r0 + 0.09f;
        u16 base = mb_count();
        for (int i = 0; i <= 40; i++) {
            float a = TAU_F * i / 40;
            mb_vert(v3(sinf(a) * r0, CAROUSEL_TOP + 0.006f, cosf(a) * r0), v3(0, 1, 0), rgb(232, 218, 190));
            mb_vert(v3(sinf(a) * r1, CAROUSEL_TOP + 0.006f, cosf(a) * r1), v3(0, 1, 0), rgb(232, 218, 190));
        }
        for (int i = 0; i < 40; i++) mb_quad(base + i * 2, base + i * 2 + 1, base + i * 2 + 3, base + i * 2 + 2);
    }
    mtx_trs(m, v3(0, 0, 0), 0, v3(0.34f, 2.9f, 0.34f));
    mb_cylinder(m, 20, false, rgb(214, 178, 106));
    for (int i = 0; i < HORSES; i++) {
        float a = TAU_F * i / HORSES;
        mtx_trs(m, v3(sinf(a) * CAROUSEL_R, 0.3f, cosf(a) * CAROUSEL_R), 0, v3(0.028f, 2.12f, 0.028f));
        mb_cylinder(m, 8, false, rgb(214, 178, 106));
    }
    // brass ring over the rider poles, with spokes up to the centre crown
    mtx_trs(m, v3(0, 2.42f, 0), 0, v3(1, 1, 1));
    mb_torus(m, 2.35f, 0.045f, 28, 4, rgb(214, 178, 106));
    for (int i = 0; i < 8; i++) {
        float an = TAU_F * (i + 0.5f) / 8;
        V3 a0 = v3(0, 2.8f, 0), a1 = v3(sinf(an) * 2.35f, 2.42f, cosf(an) * 2.35f);
        V3 d = v3_sub(a1, a0);
        V3 xc = v3_scale(v3_norm(v3_cross(d, v3(0, 1, 0))), 0.035f);
        V3 zc = v3_scale(v3_norm(v3_cross(xc, d)), 0.035f);
        Mtx sp = {{xc.x, d.x, zc.x, a0.x}, {xc.y, d.y, zc.y, a0.y}, {xc.z, d.z, zc.z, a0.z}};
        mb_cylinder(sp, 5, false, rgb(214, 178, 106));
    }
    // a compact crown on the centre pole keeps every rider's head visible from the hunt camera
    striped_cone(v3(0, 2.78f, 0), 1.5f, 0.6f, 24, rgb(246, 242, 232), rgb(44, 98, 128));
    mtx_trs(m, v3(0, 3.42f, 0), 0, v3(0.12f, 0.12f, 0.12f));
    mb_sphere(m, 10, 6, rgb(214, 178, 106));
    s_carousel = mb_end();

    // a parasol of twelve bowed panels: every other one takes the colour, the rest stay cream
    for (int half = 0; half < 2; half++) {
        mb_begin(0);
        for (int i = half; i < 12; i += 2)
            for (int side = 0; side < 2; side++) {
                u16 base = mb_count();
                GXColor c = half ? rgb(240, 232, 214) : WHITE;
                if (side) c = color_scale(c, 0.72f);
                for (int j = 0; j <= 4; j++) {
                    float u = j / 4.0f, rad = 1.3f * sinf(u * 1.5f) / sinf(1.5f), y = 2.22f - 0.5f * u * u - (side ? 0.012f : 0);
                    for (int k = 0; k < 2; k++) {
                        float a = TAU_F * (i + k) / 12;
                        V3 n = v3_norm(v3(sinf(a) * u, 1.1f - 0.4f * u, cosf(a) * u));
                        mb_vert(v3(sinf(a) * rad, y, cosf(a) * rad), side ? v3_scale(n, -1) : n, c);
                    }
                }
                for (int j = 0; j < 4; j++) {
                    u16 a = base + j * 2;
                    if (side) mb_quad(a, a + 1, a + 3, a + 2);
                    else mb_quad(a, a + 2, a + 3, a + 1);
                }
            }
        if (half) {
            part_post(v3(0, 0, 0), 0.035f, 2.26f, 8, rgb(236, 230, 218));
            part_ell(v3(0, 2.27f, 0), 0, v3(0.05f, 0.06f, 0.05f), 8, 5, rgb(236, 230, 218));
        }
        *(half ? &s_umbrella_cream : &s_umbrella) = mb_end();
    }

    mb_begin(0);
    uv_quad(1.0f, 2.0f);
    s_towel = mb_end();

    mb_begin(0);
    mb_torus(NULL, 0.46f, 0.17f, 18, 8, WHITE);
    s_tube = mb_end();

    mb_begin(0);
    uv_quad(1.0f, 1.0f);
    s_tile = mb_end();

    mb_begin(0);
    mtx_trs(m, v3(0, 0.05f, 0), 0, v3(0.22f, 0.62f, 0.22f));
    mb_cone(m, 10, false, rgb(255, 120, 40));
    mtx_trs(m, v3(0, 0, 0), 0, v3(0.6f, 0.06f, 0.6f));
    mb_box(m, rgb(255, 120, 40));
    mtx_trs(m, v3(0, 0.26f, 0), 0, v3(0.158f, 0.1f, 0.158f));
    mb_cylinder(m, 10, false, WHITE);
    s_cone = mb_end();

    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(0.06f, 2.3f, 0.06f));
    mb_cylinder(m, 6, false, rgb(70, 60, 80));
    mtx_trs(m, v3(0, 2.3f, 0), 0, v3(0.18f, 0.08f, 0.18f));
    mb_cylinder(m, 8, true, rgb(70, 60, 80));
    s_pole = mb_end();

    mb_begin(0);
    mb_sphere(NULL, 10, 7, WHITE);
    s_bulb = mb_end();

    // a resort jogging loop: clay lanes, white edges and dividers, a start line on the near straight
    mb_begin(0);
    const float half = TRACK_W * 0.5f;
    track_strip(-half, half, rgb(190, 106, 78), 0.0f);
    for (int k = 0; k <= TRACK_LANES; k++) {
        bool edge = k == 0 || k == TRACK_LANES;
        float at = -half + k * TRACK_LANE, w = edge ? 0.035f : 0.018f;
        track_strip(at - w, at + w, edge ? rgb(248, 244, 234) : rgb(232, 196, 178), 0.008f);
    }
    {
        V3 n = v3(0, 1, 0);
        float x = -0.45f, z0 = TRACK_R - half, z1 = TRACK_R + half;
        GXColor w = rgb(248, 244, 234);
        u16 a = mb_vert_uv(v3(x - 0.06f, 0.012f, z0), n, w, 0, 0.01f), b = mb_vert_uv(v3(x - 0.06f, 0.012f, z1), n, w, 0, 1),
            c = mb_vert_uv(v3(x + 0.06f, 0.012f, z1), n, w, 0.1f, 1), d = mb_vert_uv(v3(x + 0.06f, 0.012f, z0), n, w, 0.1f, 0.01f);
        mb_quad(a, b, c, d);
    }
    s_track = mb_end();
    mb_begin(0);
    build_horse();
    s_horse = mb_end();
    build_hats();
    mb_begin(0);
    build_table();
    s_table = mb_end();
    mb_begin(0);
    build_planter();
    s_planter = mb_end();
    mb_begin(0);
    build_blooms();
    s_blooms = mb_end();

    mb_begin(0);
    uv_box(3.0f);
    s_box = mb_end();

    mb_begin(0);
    mtx_trs(m, v3(0, 0.45f, 0), 0, v3(1.7f, 0.9f, 0.7f));
    mb_box(m, rgb(150, 104, 70));
    mtx_trs(m, v3(0, 0.92f, 0.02f), 0, v3(1.8f, 0.05f, 0.78f));
    mb_box(m, rgb(196, 150, 104));
    for (int k = -1; k <= 1; k += 2) {
        mtx_trs(m, v3(k * 0.82f, 0, -0.3f), 0, v3(0.05f, 2.1f, 0.05f));
        mb_cylinder(m, 6, false, rgb(90, 70, 56));
    }
    s_stall = mb_end();
    mb_begin(0);
    {
        // sloped canopy, uv'd for the stripe texture
        V3 n = v3_norm(v3(0, 1, 0.45f));
        u16 a = mb_vert_uv(v3(-0.98f, 1.75f, 0.55f), n, WHITE, 0, 1);
        u16 b = mb_vert_uv(v3(0.98f, 1.75f, 0.55f), n, WHITE, 2, 1);
        u16 c = mb_vert_uv(v3(0.98f, 2.15f, -0.45f), n, WHITE, 2, 0.001f);
        u16 d = mb_vert_uv(v3(-0.98f, 2.15f, -0.45f), n, WHITE, 0.001f, 0.001f);
        mb_quad(a, b, c, d);
        mb_quad(d, c, b, a);
    }
    s_awning = mb_end();
    build_textures();

    // a shaft of stage light: narrow at the lamp, fading to nothing at its sides and toward the floor
    mb_begin(0);
    for (int j = 0; j <= 6; j++)
        for (int i = 0; i <= 8; i++) {
            float y = j / 6.0f, x = i / 4.0f - 1, w = lerpf(0.72f, 0.1f, y), k = (1 - x * x) * (1 - x * x) * lerpf(0.3f, 1.0f, y);
            mb_vert(v3(x * w, y * 6.5f, 0), v3(0, 0, 1), rgba(255, 255, 255, (u8)(255 * k)));
        }
    for (int j = 0; j < 6; j++)
        for (int i = 0; i < 8; i++) {
            u16 a = j * 9 + i;
            mb_quad(a, a + 1, a + 10, a + 9);
        }
    s_beam = mb_end();
}

void spot_scene_free(void) {
    if (s_tex_ready) {
        tex_free(&s_tex_grit);
        tex_free(&s_tex_fine);
        tex_free(&s_tex_tile);
        tex_free(&s_tex_plank);
        tex_free(&s_tex_stripe);
        s_tex_ready = false;
    }
    Mesh** all[] = {&s_ring, &s_disc, &s_carousel, &s_horse, &s_umbrella, &s_umbrella_cream, &s_towel, &s_tube, &s_tile, &s_cone, &s_pole, &s_bulb,
                    &s_beam, &s_track, &s_box, &s_table, &s_planter, &s_blooms, &s_hat[0], &s_hat[1], &s_hat_stand[0], &s_hat_stand[1], &s_stall, &s_awning};
    for (int i = 0; i < ARRAY_LEN(all); i++) {
        if (*all[i]) mesh_free(*all[i]);
        *all[i] = NULL;
    }
}

void spot_scene_fog(void) {
    float d = spot_g.r.cam_dist;
    float start = d + 30, end = d + 150;
    if (spot_g.r.rule == R_LIGHTS) { start = d + 14; end = d + 90; }
    spot_g.scene_fog_start = start;
    spot_g.scene_fog_end = end;
    gfx_fog(world_sky_horizon(), start, end);
}

// ---------------------------------------------------------------- dressing

static bool deco_free(V3 p, float d, float gap) {
    const Round* r = &spot_g.r;
    for (int i = 0; i < r->n; i++)
        if (v3_dist_xz(p, spot_g.m[i].home) < d) return false;
    for (int i = 0; i < s_ndeco; i++)
        if (v3_dist_xz(p, s_deco[i].pos) < gap) return false;
    // keep the staging clear: the track, the dance floor, the photo steps, the lost and found table
    V3 fwd = v3(sinf(r->cam_yaw), 0, cosf(r->cam_yaw)), right = v3(fwd.z, 0, -fwd.x), q = v3_sub(p, r->c);
    float x = fabsf(v3_dot(q, right)), z = fabsf(v3_dot(q, fwd));
    if (r->rule == R_SPEED && x < TRACK_L + TRACK_R + 2.4f && z < TRACK_R + 2.2f) return false;
    if (r->dance_floor && x < (r->dance_cols * 0.5f) * DANCE_SP + 1.0f && z < (r->dance_rows * 0.5f) * DANCE_SP + 1.0f) return false;
    if (r->photo_rows && x < r->row_w[0] * 0.5f + 1.4f && z < r->photo_rows * r->row_d * 0.5f + 1.2f) return false;
    if (r->carousel && v3_dist_xz(p, r->c) < 4.2f) return false;
    if (r->rule == R_LOST && v3_dist_xz(p, r->hat_pos) < 2.6f) return false;
    return true;
}

static void add_deco(DecoKind k, V3 p, float yaw, GXColor c) {
    if (s_ndeco >= ARRAY_LEN(s_deco)) return;
    s_deco[s_ndeco].kind = k;
    s_deco[s_ndeco].pos = p;
    s_deco[s_ndeco].yaw = yaw;
    s_deco[s_ndeco].c = c;
    s_ndeco++;
}

// from the hunt camera two posts in one line read as a single post with two lamps
static bool lamp_in_line(V3 p) {
    const Camera* cam = &spot_g.r.cam;
    float x, y, z, ox, oy, oz;
    if (!spot_project(cam, v3(p.x, p.y + 2.12f, p.z), &x, &y, &z)) return false;
    for (int i = 0; i < s_ndeco; i++) {
        const Deco* d = &s_deco[i];
        if (d->kind != DECO_LANTERN || !spot_project(cam, v3(d->pos.x, d->pos.y + 2.12f, d->pos.z), &ox, &oy, &oz)) continue;
        if (fabsf(x - ox) < 48) return true;
    }
    return false;
}

// props go around the back and sides of the crowd so they frame it without hiding anyone
static void ring_decos(DecoKind k, int n, float rad, float y, Rng* rng, const GXColor* pal, int npal) {
    const Round* r = &spot_g.r;
    int placed = 0;
    for (int tries = 0; tries < 80 && placed < n; tries++) {
        float a = r->cam_yaw + PI_F + rng_range(rng, -1.9f, 1.9f);
        float rr = rad + rng_range(rng, 0, 1.4f);
        V3 p = v3(r->c.x + sinf(a) * rr, y, r->c.z + cosf(a) * rr);
        if (k != DECO_BUOY && world_island_height(p.x, p.z) < y - 0.6f) continue;
        // a towel needs level sand from end to end
        bool level = true;
        for (int q = 0; q < 4 && k == DECO_TOWEL; q++) level &= fabsf(world_island_height(p.x + (q < 2 ? q * 2 - 1 : 0), p.z + (q > 1 ? q * 2 - 5 : 0)) - y) < 0.05f;
        if (!level) continue;
        if (!deco_free(p, 1.2f, k == DECO_TOWEL ? 2.1f : k == DECO_BUOY ? 4.0f : 1.6f)) continue;
        if (k == DECO_LANTERN && lamp_in_line(p)) continue;
        add_deco(k, p, rng_range(rng, 0, TAU_F), pal[rng_int(rng, npal)]);
        placed++;
    }
}

void spot_scene_round_setup(void) {
    const Round* r = &spot_g.r;
    Rng rng = {spot_g.rng.s ^ 0x5eed1234u};
    s_ndeco = 0;
    float area = 0;
    for (int i = 0; i < r->n; i++) area = maxf(area, v3_dist_xz(spot_g.m[i].home, r->c));
    if (r->rule == R_SPEED) area = TRACK_L + TRACK_R + 1.0f;
    static const GXColor stripes[] = {{44, 98, 140, 255}, {214, 96, 80, 255}, {232, 190, 96, 255}, {60, 140, 130, 255}, {236, 232, 220, 255}};
    static const GXColor flowers[] = {{236, 120, 150, 255}, {244, 210, 110, 255}, {250, 250, 245, 255}, {170, 140, 220, 255}};
    switch (r->venue) {
        case V_BEACH:
            ring_decos(DECO_UMBRELLA, 3, area + 1.2f, r->ground, &rng, stripes, ARRAY_LEN(stripes));
            if (r->towels) ring_decos(DECO_TOWEL, 3, area + 0.6f, r->ground, &rng, stripes, ARRAY_LEN(stripes));
            break;
        case V_BAY: ring_decos(DECO_BUOY, 4, area + 1.8f, 0, &rng, stripes, 1); break;
        case V_HILL: ring_decos(DECO_FLOWER, 8, area + 0.5f, r->ground, &rng, flowers, ARRAY_LEN(flowers)); break;
        case V_PLAZA:
            // paving grows no flowers: here they come in planters, set square to the camera
            ring_decos(DECO_PLANTER, 5, area + 1.6f, r->ground, &rng, flowers, ARRAY_LEN(flowers));
            for (int i = 0; i < s_ndeco; i++) s_deco[i].yaw = r->cam_yaw + rng_range(&rng, -0.25f, 0.25f);
            break;
        default: break;
    }
    if (r->lanterns && r->venue != V_BAY) {
        static const GXColor awn[] = {{176, 52, 52, 255}, {40, 96, 140, 255}, {46, 120, 88, 255}, {196, 132, 40, 255}};
        int before = s_ndeco;
        ring_decos(DECO_STALL, 3, area + 2.0f, r->ground, &rng, awn, ARRAY_LEN(awn));
        for (int i = before; i < s_ndeco; i++)
            s_deco[i].yaw = atan2f(r->c.x - s_deco[i].pos.x, r->c.z - s_deco[i].pos.z);
    }
    if (r->lanterns) {
        static const GXColor warm[] = {{255, 214, 130, 255}, {255, 180, 110, 255}, {255, 236, 170, 255}};
        ring_decos(DECO_LANTERN, 6, area + 0.9f, r->venue == V_BAY ? 0 : r->ground, &rng, warm, ARRAY_LEN(warm));
    }
    if (r->rule == R_SPEED) {
        V3 fwd = v3(sinf(r->track_yaw), 0, cosf(r->track_yaw));
        V3 right = v3(fwd.z, 0, -fwd.x);
        // a cone at the start of each bend
        for (int k = 0; k < 4; k++) {
            float side = k < 2 ? 1 : -1, z = (k & 1) ? 1 : -1;
            add_deco(DECO_CONE, v3_add(r->c, v3_add(v3_scale(right, side * TRACK_L), v3_scale(fwd, z * 0.62f))), 0, WHITE);
        }
    }
}

// ---------------------------------------------------------------- drawing

static void draw_deco(const Deco* d, float t) {
    Mtx m;
    switch (d->kind) {
        case DECO_UMBRELLA:
            mtx_trs(m, d->pos, d->yaw, v3(1, 1, 1));
            gfx_draw_soft(s_umbrella, m, d->c);
            gfx_draw_soft(s_umbrella_cream, m, WHITE);
            gfx_shadow_blob(d->pos, 1.3f, 0.45f);
            break;
        case DECO_TOWEL:
            mtx_trs(m, v3(d->pos.x, d->pos.y + 0.025f, d->pos.z), d->yaw, v3(0.95f, 1, 1.8f));
            gfx_draw_tex2(s_towel, m, &s_tex_stripe, &s_tex_fine, 3.0f, d->c, true);
            break;
        case DECO_LANTERN:
            mtx_trs(m, d->pos, 0, v3(1, 1, 1));
            gfx_draw_soft(s_pole, m, WHITE);
            mtx_trs(m, v3(d->pos.x, d->pos.y + 2.12f, d->pos.z), 0, v3(0.17f, 0.2f, 0.17f));
            gfx_draw_unlit(s_bulb, m, d->c);
            break;
        case DECO_BUOY:
            mtx_trs(m, v3(d->pos.x, -0.08f + spot_swell(d->pos.x, d->pos.z), d->pos.z), d->yaw, v3(0.5f, 0.5f, 0.5f));
            world_draw_buoy(m, sinf(t * 1.6f + d->yaw));
            break;
        case DECO_FLOWER:
            mtx_trs(m, d->pos, d->yaw, v3(0.55f, 0.55f, 0.55f));
            world_draw_flower(m, d->c);
            break;
        case DECO_CONE:
            mtx_trs(m, d->pos, d->yaw, v3(1, 1, 1));
            gfx_draw_soft(s_cone, m, WHITE);
            break;
        case DECO_PLANTER:
            mtx_trs(m, d->pos, d->yaw, v3(1, 1, 1));
            gfx_draw_soft(s_planter, m, WHITE);
            gfx_draw_soft(s_blooms, m, d->c);
            gfx_shadow_blob(d->pos, 0.75f, 0.5f);
            break;
        case DECO_STALL:
            mtx_trs(m, d->pos, d->yaw, v3(1, 1, 1));
            gfx_draw_soft(s_stall, m, WHITE);
            gfx_draw_tex2(s_awning, m, &s_tex_stripe, &s_tex_fine, 2.0f, d->c, true);
            gfx_shadow_blob(d->pos, 1.2f, 0.4f);
            break;
    }
}

static void draw_ground_ring(V3 p, float rad, GXColor c) {
    Mtx m;
    mtx_trs(m, v3(p.x, p.y + 0.035f, p.z), 0, v3(rad, 1, rad));
    gfx_draw_unlit(s_ring, m, c);
}

void spot_scene_draw_props(float t) {
    const Round* r = &spot_g.r;
    Mtx m;
    // the island and the people keep their colours in shade: fill these props' dark sides to match
    V3 sun;
    GXColor col, amb;
    gfx_sun_get(&sun, &col, &amb);
    gfx_sun(sun, color_scale(col, 0.66f), color_scale(amb, 2.5f));
    for (int i = 0; i < s_ndeco; i++) draw_deco(&s_deco[i], t);
    for (int k = 1; k < r->photo_rows; k++) {
        // painted risers behind the front row
        float h = k * 0.36f;
        Mtx s;
        mtx_trs(s, v3_add(r->row_c[k], v3(0, h * 0.5f, 0)), r->cam_yaw, v3(r->row_w[k] + 0.4f, h, r->row_d + 0.02f));
        gfx_draw_tex2(s_box, s, &s_tex_plank, &s_tex_fine, 2.0f, k & 1 ? rgb(236, 232, 224) : rgb(220, 214, 204), true);
    }
    if (r->carousel) {
        gfx_shadow_blob(r->c, 4.3f, 0.55f);
        mtx_trs(m, v3(r->c.x, r->ground, r->c.z), -r->carousel_ang, v3(1, 1, 1));
        gfx_draw_soft(s_carousel, m, WHITE);
        for (int k = 0; k < HORSES; k++) {
            V3 p;
            float yaw;
            spot_horse(r, k, r->carousel_ang, &p, &yaw);
            mtx_trs(m, p, yaw, v3(1, 1, 1));
            gfx_draw_soft(s_horse, m, k & 1 ? rgb(255, 246, 232) : rgb(236, 206, 178));
            gfx_shadow_blob(v3(p.x, r->ground + CAROUSEL_TOP - 0.015f, p.z), 0.5f, 0.5f);
        }
    }
    if (r->dance_floor) {
        // an evening dance floor: dark slate tiles, a warm light sweeping across on the beat
        V3 fwd = v3(sinf(r->cam_yaw), 0, cosf(r->cam_yaw));
        V3 right = v3(fwd.z, 0, -fwd.x);
        int cols = r->dance_cols, rows = r->dance_rows;
        float beats = maxf(r->beats, 0), pulse = 1 - (beats - floorf(beats));
        int sweep = (int)floorf(beats) % (cols + rows);
        // a low stage with a timber edge
        mtx_trs(m, v3(r->c.x, r->ground + 0.032f, r->c.z), r->cam_yaw, v3(cols * DANCE_SP + 0.24f, 0.074f, rows * DANCE_SP + 0.24f));
        gfx_draw_tex2(s_box, m, &s_tex_plank, &s_tex_fine, 2.0f, rgb(150, 106, 70), true);
        for (int z = 0; z < rows; z++)
            for (int x = 0; x < cols; x++) {
                V3 p = v3_add(r->c, v3_add(v3_scale(right, (x - (cols - 1) * 0.5f) * DANCE_SP), v3_scale(fwd, (z - (rows - 1) * 0.5f) * DANCE_SP)));
                p.y = r->ground + 0.075f;
                GXColor base = (x + z) & 1 ? rgb(92, 102, 130) : rgb(116, 126, 154);
                float lit = (x + z == sweep ? 0.6f : abs(x + z - sweep) == 1 ? 0.22f : 0.0f) * pulse;
                mtx_trs(m, p, r->cam_yaw, v3(DANCE_SP, 1, DANCE_SP));
                gfx_draw_tex2(s_tile, m, &s_tex_tile, &s_tex_fine, 2.0f, color_lerp(base, rgb(255, 226, 172), lit), true);
            }
    }
    if (r->rule == R_SPEED) {
        // mtx_trs maps local x to right and z to fwd, matching spot_track_point
        mtx_trs(m, v3(r->c.x, r->ground + 0.04f, r->c.z), r->track_yaw, v3(1, 1, 1));
        gfx_draw_tex2(s_track, m, &s_tex_grit, &s_tex_fine, 3.0f, WHITE, true);
    }
    if (r->rule == R_SHUFFLE) {
        for (int i = 0; i < r->n; i++) {
            V3 p = r->slot_pos[i];
            draw_ground_ring(p, 0.5f, rgba(255, 255, 255, 255));
            mtx_trs(m, v3(p.x, p.y + 0.02f, p.z), 0, v3(0.48f, 1, 0.48f));
            gfx_draw_soft(s_disc, m, rgb(226, 230, 238));
        }
    }
    if (r->rule == R_LOST) {
        mtx_trs(m, r->hat_pos, r->hat_yaw, v3(1, 1, 1));
        gfx_draw_soft(s_table, m, WHITE);
        gfx_shadow_blob(r->hat_pos, 1.05f, 0.55f);
        // the hat turns slowly on its stand, a little larger than life so it reads from the sofa
        mtx_trs(m, v3(r->hat_pos.x, r->hat_pos.y + 0.757f, r->hat_pos.z), r->cam_yaw + 0.7f * sinf(t * 0.7f), v3(1.5f, 1.5f, 1.5f));
        spot_scene_draw_hat(m);
    }
    gfx_sun(sun, col, amb);
}

// the hat waiting in lost and found, on its stand with the base at the origin of m
void spot_scene_draw_hat(Mtx m) {
    const Peb* p = &spot_g.r.lost_look;
    int k = p->hat == 2;
    gfx_draw_soft(s_hat_stand[k], m, WHITE);
    gfx_draw_soft(s_hat[k], m, peb_favorite_color(p));
}

// hover rim: the same peb scaled up a few pixels, fogged flat to the player's colour and
// pushed slightly behind the real one so only the outline shows
static void draw_rim(const Member* mb, GXColor c) {
    const Camera* cam = &spot_g.cam;
    float h = spot_member_height(mb);
    float px = mb->px_h > 4 ? mb->px_h : 30;
    float s = clampf(1.0f + 9.0f / px, 1.05f, 1.4f);
    V3 back = v3_norm(v3_sub(mb->pos, cam->eye));
    V3 p = v3_add(mb->pos, v3_scale(back, 0.3f));
    p.y -= h * 0.45f * (s - 1);
    Mtx m;
    mtx_trs(m, p, mb->yaw, v3(s, s, s));
    gfx_fog(c, 0, 0.001f);
    // an outline only needs the silhouette: one lod coarser than the body is plenty
    peb_draw_lod(&mb->look, &mb->pose, m, mb->lod < 2 ? mb->lod + 1 : 2);
}

static bool silhouettes_now(void) {
    const Round* r = &spot_g.r;
    if (r->rule != R_SHADOW) return false;
    if (spot_g.phase == PH_REVEAL && spot_g.pt > 0.55f) return false;
    if (spot_g.phase == PH_TIMEUP && spot_g.pt > 0.8f) return false;
    if (spot_g.phase == PH_FINISH) return false;
    return true;
}

static int maxi(int a, int b) { return a > b ? a : b; }

static int lod_for_member(Member* mb) {
    int want = peb_lod_for(mb->pos);
    // in the reveal close-up only the answer gets full detail; everyone else sits in the shade
    bool reveal = spot_g.phase == PH_REVEAL || spot_g.phase == PH_TIMEUP;
    int idx = (int)(mb - spot_g.m);
    if (reveal && !spot_is_answer(idx) && idx != spot_g.found) {
        want = maxi(want, 1);
        // the edges of the close-up sit in the shade: far lod there
        int f = spot_g.found >= 0 ? spot_g.found : spot_g.r.target;
        if (f >= 0 && v3_dist_xz(mb->pos, spot_g.m[f].pos) > 2.6f) want = 2;
    }
    mb->lod = (s8)want;
    return want;
}

int spot_lod_count[3];

void spot_scene_draw_crowd(void) {
    const Round* r = &spot_g.r;
    Mtx m;
    spot_lod_count[0] = spot_lod_count[1] = spot_lod_count[2] = 0;
    // blob shadows first so pebs sit on them
    for (int i = 0; i < r->n; i++) {
        const Member* mb = &spot_g.m[i];
        if (mb->beh == B_SWIM || mb->beh == B_TUBE || mb->beh == B_RIDE || !mb->vis) continue;
        float y = (mb->beh == B_IDLE || mb->beh == B_SIT || mb->beh == B_DANCE || mb->beh == B_SHUFFLE) ? mb->home.y : mb->pos.y;
        float lift = maxf(0, mb->pos.y - y);
        gfx_shadow_blob(v3(mb->pos.x, y, mb->pos.z), 0.42f * (0.8f + 0.4f * mb->look.width / 255.0f) / (1 + lift), 0.6f / (1 + lift * 2));
    }
    // hover rings on the ground in each player's colour
    for (int p = 0; p < spot_g.setup.count; p++) {
        int h = spot_g.pl[p].hover;
        if (h < 0 || spot_g.phase != PH_HUNT || spot_g.pl[p].frozen > 0) continue;
        const Member* mb = &spot_g.m[h];
        float y = (mb->beh == B_SWIM || mb->beh == B_TUBE) ? r->sea_y + 0.05f + spot_swell(mb->pos.x, mb->pos.z)
                  : mb->beh == B_RIDE ? r->ground + CAROUSEL_TOP : mb->pos.y;
        draw_ground_ring(v3(mb->pos.x, y, mb->pos.z), 0.36f + 0.02f * sinf(spot_g.t * 8) + 0.06f * p, PLAYER_COLORS[p]);
    }
    for (int i = 0; i < r->n; i++) {
        const Member* mb = &spot_g.m[i];
        if (mb->beh != B_TUBE) continue;
        static const u32 tube_cols[] = {0xe2725b, 0xf0c05a, 0x5aa9d6, 0x6dbb8a, 0xf4f0e6, 0x2f6f8f};
        mtx_trs(m, v3(mb->pos.x, mb->pos.y + 0.08f, mb->pos.z), mb->yaw, v3(0.72f, 0.72f, 0.72f));
        GXColor c = hexc(tube_cols[i % ARRAY_LEN(tube_cols)]);
        gfx_draw_soft(s_tube, m, c);
    }
    bool sil = silhouettes_now();
    if (sil) gfx_fog(SIL_COLOR, 0, 0.001f);
    for (int i = 0; i < r->n; i++) {
        const Member* mb = &spot_g.m[i];
        if (!mb->vis) continue;   // off screen (zoomed reveals): skip the draw
        bool lit_now = sil && spot_g.phase == PH_REVEAL && i == spot_g.found;
        if (lit_now) spot_scene_fog();
        mtx_trs(m, mb->pos, mb->yaw, v3(1, 1, 1));
        int lod = lod_for_member(&spot_g.m[i]);
        spot_lod_count[clampi(lod, 0, 2)]++;
        peb_draw_lod(&mb->look, &mb->pose, m, lod);
        if (lit_now) gfx_fog(SIL_COLOR, 0, 0.001f);
    }
    // rims for hovered pebs (one per peb; the lowest slot's colour wins)
    if (spot_g.phase == PH_HUNT) {
        int done[MAX_PLAYERS], nd = 0;
        for (int p = 0; p < spot_g.setup.count; p++) {
            int h = spot_g.pl[p].hover;
            if (h < 0 || spot_g.pl[p].frozen > 0) continue;
            bool dup = false;
            for (int k = 0; k < nd; k++) dup |= done[k] == h;
            if (dup) continue;
            done[nd++] = h;
            draw_rim(&spot_g.m[h], color_lerp(PLAYER_COLORS[p], WHITE, 0.25f));
        }
    }
    spot_scene_fog();
}

// twins marks, shuffle spotlight and other in-world markers drawn after the crowd
void spot_scene_draw_marks(void) {
    const Round* r = &spot_g.r;
    if (r->rule == R_SHUFFLE && spot_g.phase == PH_WATCH && spot_g.pt < r->shuffle_mark + 0.2f) {
        const Member* tg = &spot_g.m[r->target];
        float a = saturate(spot_g.pt / 0.25f) * (1 - smoothstep(r->shuffle_mark - 0.2f, r->shuffle_mark + 0.2f, spot_g.pt));
        Mtx m;
        // just behind the one being watched, so the light never washes over the face
        V3 back = v3(-sinf(r->cam_yaw) * 0.35f, 0, -cosf(r->cam_yaw) * 0.35f);
        gfx_blend(BLEND_ADD);
        gfx_depth(true, false);
        gfx_quads_begin(NULL, 1);
        gfx_quad_ground(v3(tg->pos.x, tg->pos.y + 0.045f, tg->pos.z), 1.15f, 1.15f, rgba(255, 236, 180, (u8)(120 * a)));
        gfx_quads_end();
        mtx_trs(m, v3_add(tg->pos, back), r->cam_yaw, v3(1, 1, 1));
        gfx_cull(GX_CULL_NONE);
        gfx_draw_unlit(s_beam, m, rgba(255, 240, 196, (u8)(120 * a)));
        gfx_cull(GX_CULL_BACK);
        gfx_depth(true, true);
        gfx_blend(BLEND_OFF);
    }
}

// warm light sprites for lanterns at night, drawn in 2d over the darkness
void spot_scene_draw_glows(void) {
    if (!spot_g.r.lanterns) return;
    gfx_blend(BLEND_ADD);
    for (int i = 0; i < s_ndeco; i++) {
        const Deco* d = &s_deco[i];
        if (d->kind != DECO_LANTERN) continue;
        float x, y, z;
        if (!spot_project(&spot_g.cam, v3(d->pos.x, d->pos.y + 2.12f, d->pos.z), &x, &y, &z)) continue;
        float flick = 0.85f + 0.15f * sinf(spot_g.t * 9 + i * 1.7f) * sinf(spot_g.t * 4.3f + i);
        float rad = clampf(420.0f / z, 8, 40) * flick;
        d2_circle_grad(x, y, rad * 2.2f, with_alpha(d->c, 0.32f), with_alpha(d->c, 0));
        d2_circle_grad(x, y, rad * 0.7f, with_alpha(WHITE, 0.85f), with_alpha(d->c, 0));
    }
    gfx_blend(BLEND_ALPHA);
}
