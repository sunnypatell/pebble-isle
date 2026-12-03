// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// venue dressing (carousel, dance floor, track, lanterns, beach gear), crowd drawing with
// hover rims and silhouettes. meshes are built once in spot_scene_init
#include "spot_internal.h"
#include "../../core/draw2d.h"
#include "../../core/fx.h"

#include <stdlib.h>

static Mesh *s_ring, *s_disc, *s_carousel, *s_umbrella, *s_towel, *s_tube, *s_tile, *s_cone, *s_pole, *s_bulb, *s_beam, *s_track, *s_box;
static Mesh *s_stall, *s_awning;

// fraction of a peb's height from the feet to just under the hat brim
#define SPOT_HEAD_SINK 0.7f
#define TRACK_A 5.6f
#define TRACK_B 2.4f

// procedural textures for the staging props: grit for clay and fabric, slate floor tiles,
// painted plank risers and striped beach towels. generated once at init
static Texture s_tex_grit, s_tex_tile, s_tex_plank, s_tex_stripe;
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
            float v = band == 1 ? 255 : band == 3 ? 175 : 228;
            float wv = 6 * hash2(x, y);
            if (band == 1) put(x, y, v - wv, v - wv, v - wv);
            else put(x, y, v - wv, v - wv, v - wv);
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

// flat elliptical strip between two lane offsets, y-up, at the origin
static void track_strip(float in, float out, GXColor c, float y) {
    const int seg = 72;
    V3 n = v3(0, 1, 0);
    u16 base = mb_count();
    for (int i = 0; i <= seg; i++) {
        float a = TAU_F * i / seg;
        mb_vert_uv(v3(cosf(a) * (TRACK_A + in), y, sinf(a) * (TRACK_B + in)), n, c, i * 0.7f, 0.01f);
        mb_vert_uv(v3(cosf(a) * (TRACK_A + out), y, sinf(a) * (TRACK_B + out)), n, c, i * 0.7f, (out - in) * 2.0f);
    }
    for (int i = 0; i < seg; i++) {
        u16 a = base + i * 2;
        mb_tri(a, a + 3, a + 1);
        mb_tri(a, a + 2, a + 3);
    }
}

typedef enum { DECO_UMBRELLA, DECO_TOWEL, DECO_LANTERN, DECO_BUOY, DECO_FLOWER, DECO_CONE, DECO_CRATE, DECO_STALL } DecoKind;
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
    s_ring = mb_end(0);

    mb_begin(0);
    mb_disc(NULL, 28, WHITE);
    s_disc = mb_end(0);

    // carousel: platform, skirt, brass poles, striped canopy and a finial
    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(3.0f, 0.38f, 3.0f));
    mb_cylinder(m, 28, true, rgb(244, 238, 226));
    mtx_trs(m, v3(0, 0.02f, 0), 0, v3(3.08f, 0.2f, 3.08f));
    mb_cylinder(m, 28, false, rgb(40, 92, 120));
    mtx_trs(m, v3(0, 0, 0), 0, v3(0.34f, 3.4f, 0.34f));
    mb_cylinder(m, 12, false, rgb(214, 178, 106));
    for (int i = 0; i < 8; i++) {
        float a = TAU_F * i / 8;
        mtx_trs(m, v3(sinf(a) * 2.35f, 0.3f, cosf(a) * 2.35f), 0, v3(0.05f, 2.1f, 0.05f));
        mb_cylinder(m, 6, false, rgb(214, 178, 106));
    }
    // brass ring over the rider poles, with spokes up to the centre crown
    mtx_trs(m, v3(0, 2.42f, 0), 0, v3(1, 1, 1));
    mb_torus(m, 2.35f, 0.045f, 32, 5, rgb(214, 178, 106));
    for (int i = 0; i < 8; i++) {
        float an = TAU_F * (i + 0.5f) / 8;
        V3 a0 = v3(0, 3.3f, 0), a1 = v3(sinf(an) * 2.35f, 2.42f, cosf(an) * 2.35f);
        V3 d = v3_sub(a1, a0);
        V3 xc = v3_scale(v3_norm(v3_cross(d, v3(0, 1, 0))), 0.035f);
        V3 zc = v3_scale(v3_norm(v3_cross(xc, d)), 0.035f);
        Mtx sp = {{xc.x, d.x, zc.x, a0.x}, {xc.y, d.y, zc.y, a0.y}, {xc.z, d.z, zc.z, a0.z}};
        mb_cylinder(sp, 5, false, rgb(214, 178, 106));
    }
    // a compact crown on the centre pole keeps every rider's head visible from the hunt camera
    striped_cone(v3(0, 3.3f, 0), 1.7f, 0.75f, 16, rgb(246, 242, 232), rgb(44, 98, 128));
    mtx_trs(m, v3(0, 4.12f, 0), 0, v3(0.18f, 0.18f, 0.18f));
    mb_sphere(m, 10, 6, rgb(214, 178, 106));
    s_carousel = mb_end(0);

    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(0.04f, 2.0f, 0.04f));
    mb_cylinder(m, 6, false, rgb(250, 250, 250));
    striped_cone(v3(0, 1.75f, 0), 1.25f, 0.5f, 12, WHITE, rgb(255, 255, 255));
    s_umbrella = mb_end(0);

    mb_begin(0);
    {
        Mtx tm;
        mtx_trs(tm, v3(0, 0, 0), 0, v3(0.95f, 1, 1.8f));
        mb_begin(0);
        uv_quad(1.0f, 2.0f);
        Mesh* q = mb_end(0);
        s_towel = q;
        (void)tm;
    }

    mb_begin(0);
    mb_torus(NULL, 0.46f, 0.17f, 18, 8, WHITE);
    s_tube = mb_end(0);

    mb_begin(0);
    uv_quad(1.0f, 1.0f);
    s_tile = mb_end(0);

    mb_begin(0);
    mtx_trs(m, v3(0, 0.05f, 0), 0, v3(0.22f, 0.62f, 0.22f));
    mb_cone(m, 10, false, rgb(255, 120, 40));
    mtx_trs(m, v3(0, 0, 0), 0, v3(0.6f, 0.06f, 0.6f));
    mb_box(m, rgb(255, 120, 40));
    mtx_trs(m, v3(0, 0.26f, 0), 0, v3(0.158f, 0.1f, 0.158f));
    mb_cylinder(m, 10, false, WHITE);
    s_cone = mb_end(0);

    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(0.06f, 2.3f, 0.06f));
    mb_cylinder(m, 6, false, rgb(70, 60, 80));
    mtx_trs(m, v3(0, 2.3f, 0), 0, v3(0.18f, 0.08f, 0.18f));
    mb_cylinder(m, 8, true, rgb(70, 60, 80));
    s_pole = mb_end(0);

    mb_begin(0);
    mb_sphere(NULL, 10, 7, WHITE);
    s_bulb = mb_end(0);

    // a resort jogging loop: clay lanes with white edge and divider lines
    mb_begin(0);
    track_strip(-0.8f, 0.8f, rgb(196, 112, 84), 0.0f);
    track_strip(-0.85f, -0.78f, rgb(250, 246, 236), 0.006f);
    track_strip(0.78f, 0.85f, rgb(250, 246, 236), 0.006f);
    track_strip(-0.245f, -0.215f, rgb(236, 206, 190), 0.006f);
    track_strip(0.215f, 0.245f, rgb(236, 206, 190), 0.006f);
    s_track = mb_end(0);

    mb_begin(0);
    uv_box(3.0f);
    s_box = mb_end(0);

    mb_begin(0);
    mtx_trs(m, v3(0, 0.45f, 0), 0, v3(1.7f, 0.9f, 0.7f));
    mb_box(m, rgb(150, 104, 70));
    mtx_trs(m, v3(0, 0.92f, 0.02f), 0, v3(1.8f, 0.05f, 0.78f));
    mb_box(m, rgb(196, 150, 104));
    for (int k = -1; k <= 1; k += 2) {
        mtx_trs(m, v3(k * 0.82f, 0, -0.3f), 0, v3(0.05f, 2.1f, 0.05f));
        mb_cylinder(m, 6, false, rgb(90, 70, 56));
    }
    s_stall = mb_end(0);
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
    s_awning = mb_end(0);
    build_textures();

    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(1, 1, 1));
    mb_cone(m, 20, false, WHITE);
    s_beam = mb_end(0);
}

void spot_scene_free(void) {
    if (s_tex_ready) {
        tex_free(&s_tex_grit);
        tex_free(&s_tex_tile);
        tex_free(&s_tex_plank);
        tex_free(&s_tex_stripe);
        s_tex_ready = false;
    }
    Mesh** all[] = {&s_ring, &s_disc, &s_carousel, &s_umbrella, &s_towel, &s_tube, &s_tile, &s_cone, &s_pole, &s_bulb, &s_beam, &s_track, &s_box,
                    &s_stall, &s_awning};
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

static bool deco_free(V3 p, float d) {
    const Round* r = &spot_g.r;
    for (int i = 0; i < r->n; i++)
        if (v3_dist_xz(p, spot_g.m[i].home) < d) return false;
    for (int i = 0; i < s_ndeco; i++)
        if (v3_dist_xz(p, s_deco[i].pos) < 1.6f) return false;
    if (r->rule == R_SPEED) {
        // keep the track lane clear
        V3 fwd = v3(sinf(r->track_yaw), 0, cosf(r->track_yaw));
        V3 right = v3(fwd.z, 0, -fwd.x);
        V3 q = v3_sub(p, r->c);
        float x = v3_dot(q, right) / (r->track_a + 1.6f), z = v3_dot(q, fwd) / (r->track_b + 1.6f);
        if (x * x + z * z < 1.0f) return false;
    }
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

// props go around the back and sides of the crowd so they frame it without hiding anyone
static void ring_decos(DecoKind k, int n, float rad, float y, Rng* rng, const GXColor* pal, int npal) {
    const Round* r = &spot_g.r;
    int placed = 0;
    for (int tries = 0; tries < 80 && placed < n; tries++) {
        float a = r->cam_yaw + PI_F + rng_range(rng, -1.9f, 1.9f);
        float rr = rad + rng_range(rng, 0, 1.4f);
        V3 p = v3(r->c.x + sinf(a) * rr, y, r->c.z + cosf(a) * rr);
        if (k != DECO_BUOY && world_island_height(p.x, p.z) < y - 0.6f) continue;
        if (!deco_free(p, 1.2f)) continue;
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
    if (r->rule == R_SPEED) area = r->track_a + 1.0f;
    static const GXColor stripes[] = {{44, 98, 140, 255}, {214, 96, 80, 255}, {232, 190, 96, 255}, {60, 140, 130, 255}, {236, 232, 220, 255}};
    static const GXColor flowers[] = {{236, 120, 150, 255}, {244, 210, 110, 255}, {250, 250, 245, 255}, {170, 140, 220, 255}};
    switch (r->venue) {
        case V_BEACH:
            ring_decos(DECO_UMBRELLA, 3, area + 1.2f, r->ground, &rng, stripes, ARRAY_LEN(stripes));
            if (r->towels) ring_decos(DECO_TOWEL, 3, area + 0.6f, r->ground, &rng, stripes, ARRAY_LEN(stripes));
            break;
        case V_BAY: ring_decos(DECO_BUOY, 6, area + 1.5f, 0, &rng, stripes, 1); break;
        case V_HILL: ring_decos(DECO_FLOWER, 8, area + 0.5f, r->ground, &rng, flowers, ARRAY_LEN(flowers)); break;
        case V_PLAZA: ring_decos(DECO_FLOWER, 5, area + 1.0f, r->ground, &rng, flowers, ARRAY_LEN(flowers)); break;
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
        for (int k = 0; k < 4; k++) {
            float s = k < 2 ? 1 : -1, z = (k & 1) ? 1 : -1;
            V3 p = v3_add(r->c, v3_add(v3_scale(right, s * r->track_a * 0.55f), v3_scale(fwd, z * 0.0f)));
            p = v3_add(p, v3_scale(fwd, z * 0.25f * r->track_b));
            if (k < 2) add_deco(DECO_CONE, p, 0, WHITE);
        }
        add_deco(DECO_CONE, v3_add(r->c, v3_scale(right, -r->track_a * 0.55f)), 0, WHITE);
    }
}

// ---------------------------------------------------------------- drawing

static void draw_deco(const Deco* d, float t) {
    Mtx m;
    switch (d->kind) {
        case DECO_UMBRELLA:
            mtx_trs(m, d->pos, d->yaw, v3(1, 1, 1));
            gfx_draw_soft(s_umbrella, m, d->c);
            gfx_shadow_blob(d->pos, 1.3f, 0.45f);
            break;
        case DECO_TOWEL:
            mtx_trs(m, v3(d->pos.x, d->pos.y + 0.025f, d->pos.z), d->yaw, v3(0.95f, 1, 1.8f));
            gfx_draw_tex2(s_towel, m, &s_tex_stripe, &s_tex_grit, 3.0f, d->c, true);
            break;
        case DECO_LANTERN:
            mtx_trs(m, d->pos, 0, v3(1, 1, 1));
            gfx_draw_soft(s_pole, m, WHITE);
            mtx_trs(m, v3(d->pos.x, d->pos.y + 2.12f, d->pos.z), 0, v3(0.17f, 0.2f, 0.17f));
            gfx_draw_unlit(s_bulb, m, d->c);
            break;
        case DECO_BUOY:
            mtx_trs(m, v3(d->pos.x, -0.1f + 0.08f * sinf(t * 1.7f + d->yaw), d->pos.z), d->yaw, v3(0.8f, 0.8f, 0.8f));
            world_draw_buoy(m, t + d->yaw);
            break;
        case DECO_FLOWER:
            mtx_trs(m, d->pos, d->yaw, v3(0.55f, 0.55f, 0.55f));
            world_draw_flower(m, d->c);
            break;
        case DECO_CONE:
            mtx_trs(m, d->pos, d->yaw, v3(1, 1, 1));
            gfx_draw_soft(s_cone, m, WHITE);
            break;
        case DECO_CRATE:
            mtx_trs(m, d->pos, d->yaw, v3(1, 1, 1));
            world_draw_crate(m);
            break;
        case DECO_STALL:
            mtx_trs(m, d->pos, d->yaw, v3(1, 1, 1));
            gfx_draw_soft(s_stall, m, WHITE);
            gfx_draw_tex2(s_awning, m, &s_tex_stripe, &s_tex_grit, 2.0f, d->c, true);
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
    for (int i = 0; i < s_ndeco; i++) draw_deco(&s_deco[i], t);
    for (int k = 1; k < r->photo_rows; k++) {
        // painted risers behind the front row
        V3 fwd = v3(sinf(r->cam_yaw), 0, cosf(r->cam_yaw));
        float h = k * 0.36f;
        Mtx s;
        mtx_trs(s, v3_add(r->row_c[k], v3(0, h * 0.5f, 0)), r->cam_yaw, v3(r->row_w[k] + 0.4f, h, r->row_d + 0.02f));
        gfx_draw_tex2(s_box, s, &s_tex_plank, &s_tex_grit, 2.0f, k & 1 ? rgb(236, 232, 224) : rgb(220, 214, 204), true);
        (void)fwd;
    }
    if (r->carousel) {
        mtx_trs(m, r->c, -r->carousel_ang, v3(1, 1, 1));
        gfx_draw_soft(s_carousel, m, WHITE);
        gfx_shadow_blob(r->c, 3.6f, 0.5f);
    }
    if (r->dance_floor) {
        // an evening dance floor: dark slate tiles, a warm light sweeping across on the beat
        V3 fwd = v3(sinf(r->cam_yaw), 0, cosf(r->cam_yaw));
        V3 right = v3(fwd.z, 0, -fwd.x);
        int cols = (int)ceilf(r->dance_w / 1.45f) + 1, rows = (int)ceilf(r->dance_d / 1.45f) + 1;
        float beats = (spot_g.phase == PH_HUNT || spot_g.phase == PH_REVEAL) ? spot_g.hunt_t / r->beat : 0;
        float pulse = 1 - (beats - floorf(beats));
        int sweep = (int)floorf(beats) % (cols + rows);
        for (int z = 0; z < rows; z++)
            for (int x = 0; x < cols; x++) {
                float lx = (x - (cols - 1) * 0.5f) * 1.45f, lz = (z - (rows - 1) * 0.5f) * 1.45f;
                V3 p = v3_add(r->c, v3_add(v3_scale(right, lx), v3_scale(fwd, lz)));
                p.y = r->ground + 0.01f;
                GXColor base = (x + z) & 1 ? rgb(58, 64, 82) : rgb(70, 76, 96);
                float lit = (x + z == sweep ? 0.5f : abs(x + z - sweep) == 1 ? 0.18f : 0.0f) * pulse;
                mtx_trs(m, p, r->cam_yaw, v3(1.45f, 1, 1.45f));
                gfx_draw_tex2(s_tile, m, &s_tex_tile, &s_tex_grit, 2.0f, color_lerp(base, rgb(255, 222, 166), lit), true);
            }
    }
    if (r->rule == R_SPEED) {
        // mtx_trs maps local x to right and z to fwd, matching track_point
        mtx_trs(m, v3(r->c.x, r->ground + 0.04f, r->c.z), r->track_yaw, v3(1, 1, 1));
        gfx_draw_tex2(s_track, m, &s_tex_grit, &s_tex_grit, 3.0f, WHITE, true);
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
        // a small lost & found table; the hat rests on it (the owner's look with the head sunk
        // through the table top, so only the hat shows)
        const float top = 0.78f;
        Mtx s;
        mtx_trs(s, v3(r->hat_pos.x, r->hat_pos.y + top * 0.5f, r->hat_pos.z), r->hat_yaw, v3(0.9f, top, 0.7f));
        gfx_draw_tex2(s_box, s, &s_tex_plank, &s_tex_grit, 2.0f, rgb(178, 132, 92), true);
        gfx_shadow_blob(r->hat_pos, 0.7f, 0.5f);
        // a display head wearing the hat, turning slowly on the table
        PebPose pose;
        pose_reset(&pose);
        float h = peb_height(&r->poster);
        mtx_trs(m, v3(r->hat_pos.x, r->hat_pos.y + top - h * SPOT_HEAD_SINK, r->hat_pos.z), r->hat_yaw + 0.5f * sinf(t * 0.6f), v3(1, 1, 1));
        peb_draw_lod(&r->poster, &pose, m, 0);
    }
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

// finer lods cost cpu the first time a guest is drawn at them (faces get rasterized), so only
// a few guests may step up per frame; stepping down is immediate
static int maxi(int a, int b) { return a > b ? a : b; }

static int lod_for_member(Member* mb, int* budget) {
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
    if (want < mb->lod) {
        if (*budget <= 0) return mb->lod;
        (*budget)--;
    }
    mb->lod = (s8)want;
    return want;
}

int spot_lod_count[3];

void spot_scene_draw_crowd(void) {
    const Round* r = &spot_g.r;
    Mtx m;
    int upgrades = spot_g.phase == PH_REVEAL || spot_g.phase == PH_TIMEUP ? 2 : 3;
    spot_lod_count[0] = spot_lod_count[1] = spot_lod_count[2] = 0;
    // blob shadows first so pebs sit on them
    for (int i = 0; i < r->n; i++) {
        const Member* mb = &spot_g.m[i];
        if (mb->beh == B_SWIM || mb->beh == B_TUBE || !mb->vis) continue;
        float y = mb->beh == B_RIDE ? r->ground + 0.4f
                : (mb->beh == B_IDLE || mb->beh == B_SIT || mb->beh == B_DANCE || mb->beh == B_SHUFFLE) ? mb->home.y : mb->pos.y;
        float lift = maxf(0, mb->pos.y - y);
        gfx_shadow_blob(v3(mb->pos.x, y, mb->pos.z), 0.42f * (0.8f + 0.4f * mb->look.width / 255.0f) / (1 + lift), 0.6f / (1 + lift * 2));
    }
    // hover rings on the ground in each player's colour
    for (int p = 0; p < spot_g.setup.count; p++) {
        int h = spot_g.pl[p].hover;
        if (h < 0 || spot_g.phase != PH_HUNT || spot_g.pl[p].frozen > 0) continue;
        const Member* mb = &spot_g.m[h];
        float y = (mb->beh == B_SWIM || mb->beh == B_TUBE) ? r->sea_y + 0.05f : mb->beh == B_RIDE ? mb->pos.y - 0.22f : mb->pos.y;
        draw_ground_ring(v3(mb->pos.x, y, mb->pos.z), 0.36f + 0.02f * sinf(spot_g.t * 8) + 0.06f * p, PLAYER_COLORS[p]);
    }
    for (int i = 0; i < r->n; i++) {
        const Member* mb = &spot_g.m[i];
        if (mb->beh != B_TUBE) continue;
        static const u32 tube_cols[] = {0xe2725b, 0xf0c05a, 0x5aa9d6, 0x6dbb8a, 0xf4f0e6, 0x2f6f8f};
        mtx_trs(m, v3(mb->pos.x, r->sea_y + 0.02f + (mb->pos.y - (r->sea_y - 0.06f)), mb->pos.z), mb->yaw, v3(0.72f, 0.72f, 0.72f));
        GXColor c = hexc(tube_cols[i % ARRAY_LEN(tube_cols)]);
        gfx_draw_soft(s_tube, m, c);
    }
    bool sil = silhouettes_now();
    if (sil) gfx_fog(SIL_COLOR, 0, 0.001f);
    extern int spot_warm_third(void);
    int warm = spot_warm_third();
    for (int i = 0; i < r->n; i++) {
        const Member* mb = &spot_g.m[i];
        if (!mb->vis) continue;   // off screen (zoomed reveals): skip the draw
        if (warm >= 0 && i % 3 != warm) continue;
        bool lit_now = sil && spot_g.phase == PH_REVEAL && i == spot_g.found;
        if (lit_now) spot_scene_fog();
        mtx_trs(m, mb->pos, mb->yaw, v3(1, 1, 1));
        int lod = lod_for_member(&spot_g.m[i], &upgrades);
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
        mtx_trs(m, v3(tg->pos.x, tg->pos.y + 6.0f, tg->pos.z), 0, v3(0.85f, -6.0f, 0.85f));
        gfx_blend(BLEND_ADD);
        gfx_depth(true, false);
        gfx_cull(GX_CULL_NONE);
        gfx_draw_unlit(s_beam, m, rgba(255, 240, 190, (u8)(70 * a)));
        gfx_cull(GX_CULL_BACK);
        gfx_depth(true, true);
        gfx_blend(BLEND_OFF);
        draw_ground_ring(tg->pos, 0.7f, rgba(255, 220, 90, 255));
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
