// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// render: glider/ring/star meshes, chase cameras and the per-view 3d pass
#include "glide_int.h"
#include "../../core/crowd.h"
#include "../../core/fx.h"
#include "../../core/mem.h"
#include "../../core/test.h"


static Mesh* s_sail[MAX_PLAYERS];
static Mesh *s_frame, *s_ring[4], *s_ring_fin[2], *s_star;
static Texture s_tex_chev, s_tex_fabric, s_tex_edge;
static bool s_tex_ok;
static Mtx s_view;
static V3 s_eye;
// view frustum for sphere tests: geometry behind or beside the camera still costs triangles
static V3 s_cf, s_cr, s_cu;
static float s_tx, s_ty, s_sx, s_sy, s_far;
static float s_px;                 // height of one console pixel, per unit of distance

static void frustum_setup(const GlView* v) {
    const Camera* c = &v->camera;
    s_cf = v3_norm(v3_sub(c->target, c->eye));
    s_cr = v3_norm(v3_cross(s_cf, c->up));
    s_cu = v3_cross(s_cr, s_cf);
    s_ty = tanf(c->fovy * 0.5f * PI_F / 180.0f);
    s_tx = s_ty * v->w / v->h;
    s_sx = sqrtf(1.0f + s_tx * s_tx);
    s_sy = sqrtf(1.0f + s_ty * s_ty);
    s_far = c->zfar;
    s_px = 2.0f * s_ty / v->h;
}

static bool visible(V3 p, float r) {
    V3 d = v3_sub(p, s_eye);
    float z = v3_dot(d, s_cf);
    if (z < -r || z > s_far + r) return false;
    return fabsf(v3_dot(d, s_cr)) <= z * s_tx + r * s_sx && fabsf(v3_dot(d, s_cu)) <= z * s_ty + r * s_sy;
}

static const GXColor SAIL_WHITE = {243, 245, 248, 255};
static const GXColor CARBON = {38, 42, 54, 255};
static const GXColor ALLOY = {196, 202, 212, 255};
static const GXColor GOLD = {255, 188, 54, 255};
static const GXColor GOLD_GLOW = {255, 222, 134, 255};
static const GXColor GOLD_HAZE = {255, 246, 220, 255};

// ---------------------------------------------------------------- mesh building

static void quad_uv(V3 a, V3 b, V3 c, V3 d, V3 na, V3 nb, V3 nc, V3 nd, const float* uv, V3 want, GXColor col) {
    u16 i0 = mb_vert_uv(a, na, col, uv[0], uv[1]), i1 = mb_vert_uv(b, nb, col, uv[2], uv[3]);
    u16 i2 = mb_vert_uv(c, nc, col, uv[4], uv[5]), i3 = mb_vert_uv(d, nd, col, uv[6], uv[7]);
    if (v3_dot(v3_cross(v3_sub(b, a), v3_sub(c, a)), want) >= 0) mb_quad(i0, i1, i2, i3);
    else mb_quad(i0, i3, i2, i1);
}

// high-aspect sport sail: u runs keel -> tip, v leading -> trailing edge
static V3 sail_p(float u, float v, float side) {
    V3 nose = v3(0, 0.12f, 1.18f), tip = v3(side * 2.45f, 0.02f, -0.62f), tail = v3(0, 0.15f, -0.72f);
    V3 le = v3_lerp(nose, tip, u), te = v3_lerp(tail, tip, u);
    te.z += 0.05f * fabsf(sinf(u * PI_F * 4.0f)) * (1.0f - u);
    V3 p = v3_lerp(le, te, v);
    p.y += 0.13f * sinf(PI_F * v) * (1.0f - 0.8f * u);
    return p;
}

static V3 sail_n(float u, float v, float side) {
    const float e = 0.01f;
    V3 du = v3_sub(sail_p(minf(u + e, 1), v, side), sail_p(maxf(u - e, 0), v, side));
    V3 dv = v3_sub(sail_p(u, minf(v + e, 1), side), sail_p(u, maxf(v - e, 0), side));
    V3 n = v3_norm(v3_cross(du, dv));
    return n.y < 0 ? v3_scale(n, -1) : n;
}

static Mesh* build_sail(GXColor main, GXColor accent) {
    static const float U[] = {0.0f, 0.22f, 0.45f, 0.68f, 0.88f, 1.0f};
    static const float V[] = {0.0f, 0.15f, 0.19f, 0.45f, 0.72f, 1.0f};
    const float TH = 0.045f;
    mb_begin(0);
    for (int s = 0; s < 2; s++) {
        float side = s ? -1.0f : 1.0f;
        for (int a = 0; a < 5; a++)
            for (int b = 0; b < 5; b++) {
                float u0 = U[a], u1 = U[a + 1], v0 = V[b], v1 = V[b + 1];
                // color-blocked sport sail: white leading edge and center section, a dark pinstripe,
                // pilot color across the wings so racers read from behind
                GXColor c = b == 0 ? SAIL_WHITE : b == 1 ? accent : b == 4 ? color_lerp(main, SAIL_WHITE, 0.55f) : main;
                if (a == 0 && b >= 2) c = SAIL_WHITE;
                if (a == 4) c = b == 1 ? accent : SAIL_WHITE;
                V3 p00 = sail_p(u0, v0, side), p10 = sail_p(u1, v0, side), p11 = sail_p(u1, v1, side), p01 = sail_p(u0, v1, side);
                V3 n00 = sail_n(u0, v0, side), n10 = sail_n(u1, v0, side), n11 = sail_n(u1, v1, side), n01 = sail_n(u0, v1, side);
                // shading is baked: a translucent sail keeps its color at any bank instead of going black away from the sun
                V3 nc = v3_norm(v3_add(v3_add(n00, n10), v3_add(n11, n01)));
                float key = saturate(v3_dot(nc, v3_norm(v3(0.2f * side, 0.75f, 0.65f))));
                GXColor under = color_scale(c, 0.8f + 0.08f * (1.0f - key));
                c = color_scale(c, 0.8f + 0.2f * key);
                float uv[8] = {u0 * 5, v0 * 2.5f, u1 * 5, v0 * 2.5f, u1 * 5, v1 * 2.5f, u0 * 5, v1 * 2.5f};
                quad_uv(p00, p10, p11, p01, n00, n10, n11, n01, uv, v3(0, 1, 0), c);
                V3 dn = v3(0, -TH, 0);
                quad_uv(v3_add(p00, dn), v3_add(p10, dn), v3_add(p11, dn), v3_add(p01, dn), v3_scale(n00, -1), v3_scale(n10, -1),
                        v3_scale(n11, -1), v3_scale(n01, -1), uv, v3(0, -1, 0), under);
                if (b == 0 || b == 4) {
                    float v = b == 0 ? 0.0f : 1.0f;
                    V3 e0 = sail_p(u0, v, side), e1 = sail_p(u1, v, side), out = b == 0 ? v3(0, 0, 1) : v3(0, 0, -1);
                    quad_uv(e0, e1, v3_add(e1, dn), v3_add(e0, dn), out, out, out, out, uv, out, color_scale(c, 0.9f));
                }
            }
    }
    // small swept winglets at the tips
    for (int s2 = 0; s2 < 2; s2++) {
        float side = s2 ? -1.0f : 1.0f;
        V3 t0 = sail_p(0.97f, 0.1f, side), t1 = sail_p(0.97f, 0.95f, side);
        V3 top0 = v3_add(t0, v3(side * 0.02f, 0.05f, -0.1f)), top1 = v3_add(t1, v3(side * 0.06f, 0.34f, -0.18f));
        V3 n = v3(side, 0, 0);
        float uv[8] = {0, 0, 1, 0, 1, 1, 0, 1};
        quad_uv(t0, t1, top1, top0, n, n, n, n, uv, n, accent);
        V3 nb = v3_scale(n, -1);
        quad_uv(t0, top0, top1, t1, nb, nb, nb, nb, uv, nb, color_scale(accent, 0.85f));
    }
    return mb_end();
}

static void tube(V3 a, V3 b, float r, int seg, GXColor c) {
    V3 d = v3_sub(b, a);
    V3 dn = v3_norm(d);
    V3 e1 = fabsf(dn.y) < 0.9f ? v3_norm(v3_cross(dn, v3(0, 1, 0))) : v3_norm(v3_cross(dn, v3(1, 0, 0)));
    V3 e2 = v3_cross(e1, dn);
    Mtx m;
    m[0][0] = e1.x * r; m[0][1] = d.x; m[0][2] = e2.x * r; m[0][3] = a.x;
    m[1][0] = e1.y * r; m[1][1] = d.y; m[1][2] = e2.y * r; m[1][3] = a.y;
    m[2][0] = e1.z * r; m[2][1] = d.z; m[2][2] = e2.z * r; m[2][3] = a.z;
    mb_cylinder(m, seg, true, c);
}

static const V3 NOSE = {0, 0.17f, 1.2f}, TIP = {2.42f, 0.03f, -0.6f}, TAIL = {0, 0.12f, -0.78f}, KINGPOST = {0, 0.62f, 0.06f};

static Mesh* build_frame(void) {
    mb_begin(0);
    V3 bar = GL_BAR;
    tube(NOSE, TIP, 0.045f, 8, CARBON);
    tube(NOSE, v3(-TIP.x, TIP.y, TIP.z), 0.045f, 8, CARBON);
    tube(v3(0, 0.1f, 1.18f), TAIL, 0.036f, 8, CARBON);
    tube(v3(0, 0.26f, 0.16f), KINGPOST, 0.026f, 6, CARBON);
    for (int s = -1; s <= 1; s += 2) tube(v3(0, 0.06f, 0.16f), v3(s * GL_BAR_W, bar.y, bar.z), 0.026f, 8, ALLOY);
    tube(v3(-GL_BAR_W - 0.05f, bar.y, bar.z), v3(GL_BAR_W + 0.05f, bar.y, bar.z), 0.026f, 8, CARBON);
    return mb_end();
}

// torus around the y axis built slice by slice so the finish hoop gets crisp checker blocks
static Mesh* build_checker_torus(float R, float r, int blocks, int slices, int sv) {
    mb_begin(0);
    int su = blocks * slices;
    for (int i = 0; i < su; i++) {
        GXColor c = (i / slices & 1) ? rgb(36, 40, 56) : rgb(248, 248, 250);
        u16 base = mb_count();
        for (int k = 0; k < 2; k++) {
            float a = TAU_F * (i + k) / su;
            for (int j = 0; j <= sv; j++) {
                float b = TAU_F * j / sv;
                V3 nn = v3(cosf(b) * sinf(a), sinf(b), cosf(b) * cosf(a));
                mb_vert(v3((R + r * cosf(b)) * sinf(a), r * sinf(b), (R + r * cosf(b)) * cosf(a)), nn, c);
            }
        }
        for (int j = 0; j < sv; j++) {
            u16 a0 = base + j, a1 = base + j + 1, b0 = base + (sv + 1) + j, b1 = b0 + 1;
            mb_tri(a0, b0, a1);
            mb_tri(b0, b1, a1);
        }
    }
    return mb_end();
}

// a cut-metal star. the facets carry their own light and shade, so it reads as gold from any side
static Mesh* build_star(void) {
    mb_begin(MB_FLAT);
    V3 rim[10];
    for (int i = 0; i < 10; i++) {
        float a = TAU_F * i / 10, rr = (i & 1) ? 0.44f : 1.0f;
        rim[i] = v3(sinf(a) * rr, cosf(a) * rr, 0);
    }
    for (int side = -1; side <= 1; side += 2) {
        V3 f = v3(0, 0, 0.3f * side), n = v3(0, 0, (float)side);
        for (int i = 0; i < 10; i++) {
            V3 p = rim[i], q = rim[(i + 1) % 10], mid = v3_lerp(p, q, 0.5f);
            // lit from the upper left on both faces
            float key = saturate(0.5f + 0.5f * v3_dot(v3_norm(mid), v3_norm(v3(-0.5f * side, 1, 0)))) * 0.6f + ((i & 1) ? 0.4f : 0.0f);
            GXColor c = color_lerp(rgb(224, 142, 22), rgb(255, 232, 132), key);
            u16 a0 = mb_vert(f, n, c), a1 = mb_vert(p, n, c), a2 = mb_vert(q, n, c);
            if (v3_cross(v3_sub(p, f), v3_sub(q, f)).z * side > 0) mb_tri(a0, a1, a2);
            else mb_tri(a0, a2, a1);
        }
    }
    return mb_end();
}

static void build_textures(void) {
    static u8 px[64 * 64 * 4];
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float u = (x + 0.5f) / 64.0f - 0.5f, v = (y + 0.5f) / 64.0f;
            float a = 0;
            for (int k = 0; k < 2; k++) {
                float c = 0.3f + 0.4f * k + fabsf(u) * 0.9f;
                a = maxf(a, (1.0f - smoothstep(0.05f, 0.09f, fabsf(v - c))) * (1.0f - smoothstep(0.36f, 0.44f, fabsf(u))));
            }
            u8* p = px + (y * 64 + x) * 4;
            p[0] = p[1] = p[2] = 255;
            p[3] = (u8)(a * 255);
        }
    tex_create(&s_tex_chev, 64, 64, px, GX_TF_IA8, true, true);
    // ripstop sail cloth: a faint square weave with a soft panel seam
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float g = 238;
            if (x % 8 == 0 || y % 8 == 0) g -= 10;
            if (y >= 30 && y <= 33) g -= 18 * (1.0f - fabsf(y - 31.5f) / 2.0f);
            g += ((x * 7 + y * 13) % 5) - 2;
            u8* p = px + (y * 64 + x) * 4;
            p[0] = p[1] = p[2] = (u8)clampf(g, 0, 255);
            p[3] = 255;
        }
    tex_create(&s_tex_fabric, 64, 64, px, GX_TF_IA8, true, true);
    // across a strip: the top half is a soft glow, the bottom half cloth with a clean edge
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 32; x++) {
            float d = fabsf((x + 0.5f) / 16.0f - 1);
            float a = y < 8 ? (1 - d * d) * (1 - d * d) * (1 - d * d) : 1.0f - smoothstep(0.78f, 0.98f, d);
            u8* q = px + (y * 32 + x) * 4;
            q[0] = q[1] = q[2] = 255;
            q[3] = (u8)(a * 255);
        }
    tex_create(&s_tex_edge, 32, 16, px, GX_TF_IA8, false, true);
    s_tex_ok = true;
}

void gl_render_init(void) {
    for (int i = 0; i < g.n; i++) {
        GXColor accent = color_lerp(PLAYER_COLORS_DARK[i], rgb(30, 34, 48), 0.4f);
        s_sail[i] = build_sail(PLAYER_COLORS[i], accent);
    }
    s_frame = build_frame();
    static const u8 SEG[4][2] = {{72, 12}, {44, 8}, {28, 6}, {18, 4}};
    for (int i = 0; i < 4; i++) { mb_begin(0); mb_torus(NULL, 1.0f, 0.055f, SEG[i][0], SEG[i][1], WHITE); s_ring[i] = mb_end(); }
    s_ring_fin[0] = build_checker_torus(1.0f, 0.07f, 36, 2, 10);
    s_ring_fin[1] = build_checker_torus(1.0f, 0.07f, 36, 1, 6);
    s_star = build_star();
    build_textures();
}

void gl_render_free(void) {
    for (int i = 0; i < MAX_PLAYERS; i++) { mesh_free(s_sail[i]); s_sail[i] = NULL; }
    for (int i = 0; i < 4; i++) { mesh_free(s_ring[i]); s_ring[i] = NULL; }
    for (int i = 0; i < 2; i++) { mesh_free(s_ring_fin[i]); s_ring_fin[i] = NULL; }
    mesh_free(s_frame); mesh_free(s_star);
    s_frame = s_star = NULL;
    if (s_tex_ok) { tex_free(&s_tex_chev); tex_free(&s_tex_fabric); tex_free(&s_tex_edge); }
    s_tex_ok = false;
}

// ---------------------------------------------------------------- camera

// how far one gets from a toward b before something solid comes within room, at most the whole way
float gl_sight(V3 a, V3 b, float room) {
    V3 d = v3_sub(b, a);
    float l = v3_len(d), s = 0;
    while (s < l) {
        float gap = world_solid_dist(v3_add(a, v3_scale(d, s / l)), NULL);
        if (gap < room) return s;
        s += maxf(gap - room, 0.3f);
    }
    return l;
}

// a wall between the pilot and the eye brings the eye in along the line, or up when that gets too close
static void see_round(GlCam* c, V3 pilot, bool snap) {
    const float NEAR = 1.6f, MIN = 3.6f;   // what is this close to the pilot cannot hide it; nearer the sail fills the view
    float boom = 1, lift = 0, best = 0;
    for (int k = 0; k < 4 && best < 1; k++) {
        V3 d = v3_sub(v3_add(c->eye, v3(0, k * 2.0f, 0)), pilot);
        float l = v3_len(d), s = NEAR + gl_sight(v3_add(pilot, v3_scale(d, NEAR / l)), v3_add(pilot, d), 0.9f), ok = minf(s / minf(MIN, l), 1);
        if (ok <= best) continue;
        best = ok;
        boom = maxf(minf(s, l), MIN) / l;
        lift = k * 2.0f;
    }
    c->boom = snap ? boom : approach(c->boom, boom, boom < c->boom ? 14.0f : 2.5f);
    c->lift = snap ? lift : approach(c->lift, lift, lift > c->lift ? 8.0f : 2.5f);
}

void gl_cam_update(GlView* v, float intro_k, bool snap) {
    const GlRacer* r = &g.r[v->racer];
    GlCam* c = &v->cam;
    if (!c->init) snap = true;
    c->init = true;
    float spd = saturate((r->speed - GL_SPD_CRUISE) / 14.0f);
    float yaw_t = r->yaw, pitch_t = r->pitch * 0.45f - 0.03f;
    if (snap) { c->yaw = yaw_t; c->pitch = pitch_t; }
    c->yaw = approach_angle(c->yaw, yaw_t, r->braking ? 4.6f : 3.4f);
    c->pitch = approach(c->pitch, pitch_t, 2.2f);
    float dist = 7.4f + spd * 1.6f + r->boost_vis * 0.9f;
    V3 dir = v3(sinf(c->yaw) * cosf(c->pitch), sinf(c->pitch), cosf(c->yaw) * cosf(c->pitch));
    V3 eye_t = v3_add(v3_sub(r->pos, v3_scale(dir, dist)), v3(0, 1.8f, 0));
    V3 look_t = v3_add(v3_add(r->pos, v3_scale(dir, 6.0f)), v3(0, 0.1f, 0));
    float home = r->finished ? ease_in_out(saturate((g.race_t - r->finish_time - 0.3f) / 1.5f)) : 0;
    if (home > 0) {
        // past the line it swings round in front and rides along, looking back at the pilot
        float a = r->yaw + lerpf(PI_F, 0.5f + 0.25f * sinf(g.t * 0.5f), home), d = lerpf(dist, 6.2f, home);
        eye_t = v3_add(r->pos, v3(sinf(a) * d, lerpf(eye_t.y - r->pos.y, -0.1f, home), cosf(a) * d));
        // the pilot sits above the place card, or under it in the upper split views, where it hangs higher
        look_t = v3_lerp(look_t, v3_sub(r->pos, v3(0, g.nviews > 1 && v->y <= 0 ? 0.1f : 1.15f, 0)), minf(home * 2.0f, 1.0f));
        c->eye = v3_add(c->eye, v3_scale(r->vel, DT));   // it flies with the glider, only the swing is eased
    }
    if (snap) { c->eye = eye_t; c->look = look_t; }
    float er = home > 0 ? 6.0f : 11.0f;
    c->eye = v3(approach(c->eye.x, eye_t.x, er), approach(c->eye.y, eye_t.y, er), approach(c->eye.z, eye_t.z, er));
    c->look = v3(approach(c->look.x, look_t.x, 15), approach(c->look.y, look_t.y, 15), approach(c->look.z, look_t.z, 15));
    // never let the eye land on the sail
    V3 off = v3_sub(c->eye, r->pos);
    float od = v3_len(off), keep_d = 4.0f;
    if (od < keep_d) c->eye = v3_add(r->pos, od > 0.01f ? v3_scale(off, keep_d / od) : v3(0, keep_d, 0));
    float gy = gl_ground(c->eye.x, c->eye.z) + 1.4f;
    if (c->eye.y < gy) c->eye.y = gy;
    see_round(c, r->pos, snap);

    float aspect = v->w / v->h;
    float base = 2.0f * atanf(tanf(29.5f * PI_F / 180.0f) * (16.0f / 9.0f) / aspect) * 180.0f / PI_F;
    base = clampf(base, 36.0f, 60.0f);
    if (g.nviews > 2) base -= 6.0f;   // quadrants: a tighter frustum lets the world cull more
    float sway = gfx_sway(), want = base + (spd * 6.0f + r->boost_vis * 9.0f + (r->boost_ring_t > 0 ? 4.0f : 0.0f)) * (0.25f + 0.75f * sway);
    want = lerpf(want, 42.0f, home);
    c->fov = snap ? base : approach(c->fov, want, 5.0f);
    c->shake = approach(c->shake, 0, 5.0f);
    c->kick = approach(c->kick, 0, 7.5f);

    V3 eye = v3_add(r->pos, v3_scale(v3_add(v3_sub(c->eye, r->pos), v3(0, c->lift, 0)), c->boom)), look = c->look, way;
    float gap = world_solid_dist(eye, &way);
    if (gap < 0.6f) eye = v3_add(eye, v3_scale(way, 0.6f - gap));
    if (v->track_t > 0) {
        // trackside cut: a fixed camera beside the gate watching the pilot sweep through
        v->camera.eye = v->track_eye;
        v->camera.target = v3_sub(r->pos, v3(0, 0.4f, 0));
        v->camera.up = v3(0, 1, 0);
        v->camera.fovy = clampf(52.0f - v3_dist(v->track_eye, r->pos) * 0.4f, 28.0f, 50.0f);
        v->camera.znear = 0.3f;
        v->camera.zfar = 520.0f;
        return;
    }
    if (intro_k > 0) {
        float a = gC.start_yaw + 2.4f - intro_k * 1.1f;
        V3 mid = gC.start_pos;
        V3 ie = v3(mid.x + sinf(a) * 26.0f, mid.y + 7.0f + intro_k * 5.0f, mid.z + cosf(a) * 26.0f);
        ie.y = maxf(ie.y, gl_ground(ie.x, ie.z) + 3.0f);
        float k = ease_in_out(intro_k);
        eye = v3_lerp(eye, ie, k);
        look = v3_lerp(look, v3_add(mid, v3(0, 0.5f, 0)), k);
    }
    float t = g.t;
    V3 sh = v3_scale(v3(sinf(t * 41.0f), sinf(t * 37.0f + 1.0f), sinf(t * 29.0f + 2.0f)), c->shake * 0.5f * sway);
    eye = v3_add(eye, sh);
    V3 f = v3_norm(v3_sub(look, eye));
    V3 right = v3_norm(v3_cross(f, v3(0, 1, 0)));
    V3 up0 = v3_cross(right, f);
    float roll = r->finished ? 0 : r->bank * 0.3f * (1.0f - intro_k) * sway;
    c->up = v3_add(v3_scale(up0, cosf(roll)), v3_scale(right, sinf(roll)));
    v->camera.eye = eye;
    v->camera.target = look;
    v->camera.up = c->up;
    v->camera.fovy = c->fov + c->kick * sway;
    v->camera.znear = 0.3f;
    // split views see less: a nearer far plane lets the world cull far terrain and pull fog in
    v->camera.zfar = g.nviews == 1 ? 520.0f : g.nviews == 2 ? 220.0f : 90.0f;
}

// ---------------------------------------------------------------- direct-mode helpers

static void direct_begin(const Texture* t, BlendMode b) {
    gfx_billboard(v3(0, -1000, 0), 0, 0, 0, rgba(0, 0, 0, 0), t);
    gfx_blend(b);
    gfx_depth(true, false);
    gfx_cull(GX_CULL_NONE);
}

static void direct_end(void) {
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
    gfx_cull(GX_CULL_BACK);
}

static inline void dv(V3 p, GXColor c, float u, float v) {
    guVector o;
    guVecMultiply(s_view, &p, &o);
    GX_Position3f32(o.x, o.y, o.z);
    GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_TexCoord2f32(u, v);
}

static void oquad(V3 c, V3 ax, V3 ay, GXColor col, float u0, float v0, float u1, float v1) {
    gfx_count(2, 0);
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    dv(v3_sub(v3_sub(c, ax), ay), col, u0, v1);
    dv(v3_sub(v3_add(c, ax), ay), col, u1, v1);
    dv(v3_add(v3_add(c, ax), ay), col, u1, v0);
    dv(v3_add(v3_sub(c, ax), ay), col, u0, v0);
    GX_End();
}

// many camera-facing sprites in one draw: call bb() exactly n times between begin and end
static void bb_begin(const Texture* t, BlendMode b, int n) {
    direct_begin(t, b);
    gfx_count((u32)(n * 2), 0);
    GX_Begin(GX_QUADS, GX_VTXFMT1, (u16)(n * 4));
}
static void bb(V3 p, float s, GXColor c) {
    guVector o;
    guVecMultiply(s_view, &p, &o);
    float h = s * 0.5f;
    GX_Position3f32(o.x - h, o.y + h, o.z); GX_Color4u8(c.r, c.g, c.b, c.a); GX_TexCoord2f32(0, 0);
    GX_Position3f32(o.x + h, o.y + h, o.z); GX_Color4u8(c.r, c.g, c.b, c.a); GX_TexCoord2f32(1, 0);
    GX_Position3f32(o.x + h, o.y - h, o.z); GX_Color4u8(c.r, c.g, c.b, c.a); GX_TexCoord2f32(1, 1);
    GX_Position3f32(o.x - h, o.y - h, o.z); GX_Color4u8(c.r, c.g, c.b, c.a); GX_TexCoord2f32(0, 1);
}
static void bb_end(void) {
    GX_End();
    direct_end();
}

// camera-facing strip through n points, each with its own half width and color
enum { LANE_GLOW, LANE_CLOTH };
static void strip(const V3* p, const float* w, const GXColor* c, int n, int lane) {
    if (n < 2) return;
    float tv = lane == LANE_GLOW ? 0.25f : 0.75f;
    gfx_count((u32)((n - 1) * 2), 0);
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, (u16)(n * 2));
    for (int k = 0; k < n; k++) {
        V3 a = p[k > 0 ? k - 1 : 0], b = p[k < n - 1 ? k + 1 : n - 1];
        V3 along = v3_sub(b, a), view = v3_sub(s_eye, p[k]), side = v3_cross(along, view);
        float l = v3_len(side), z = maxf(-v3_dot(view, s_cf), 0.0f);
        // seen end on a strip has no width; closing it there keeps it from twisting over itself
        float open = smoothstep(0.0f, 0.25f, l / maxf(v3_len(along) * v3_len(view), 1e-5f));
        // a hairline fades instead of breaking up into dots
        float half = w[k], thin = s_px * z;
        GXColor col = c[k];
        if (half < thin) { col.a = (u8)(col.a * half / thin); half = thin; }
        side = l > 1e-5f ? v3_scale(side, half * open / l) : v3(0, 0, 0);
        dv(v3_add(p[k], side), col, 0, tv);
        dv(v3_sub(p[k], side), col, 1, tv);
    }
    GX_End();
}

static void line3(V3 a, V3 b, float half, GXColor c) {
    V3 p[2] = {a, b};
    float w[2] = {half, half};
    GXColor col[2] = {c, c};
    strip(p, w, col, 2, LANE_CLOTH);
}

// ---------------------------------------------------------------- rings

typedef struct { GXColor core, glow; float drop, fade; bool next, flash; } RingLook;

#define FLASH_T 0.35f
#define MISS_T  0.8f

static RingLook ring_look(const GlRacer* r, int i) {
    const GlRing* k = &gC.ring[i];
    int rel = (i - r->next_ring + gC.nrings) % gC.nrings;
    bool boost = k->kind == RK_BOOST, fin = k->kind == RK_FINISH;
    RingLook L = {boost ? rgb(110, 212, 250) : fin ? WHITE : rgb(236, 243, 250), GOLD_GLOW, 0, 1, false, false};
    if (!r->finished && rel == 0) {
        L.next = true;
        L.core = boost ? rgb(140, 226, 255) : fin ? WHITE : GOLD;
        L.glow = boost ? rgb(150, 232, 255) : GOLD_GLOW;
    } else {
        // later gates step back into the haze, so the lit one always leads
        L.core = color_lerp(L.core, world_sky_horizon(), r->finished ? 0.5f : rel == 1 ? 0.0f : rel <= 3 ? 0.3f : 0.55f);
    }
    if (i == r->last_ring && r->pass_t < FLASH_T) {
        L.next = false;
        L.flash = true;
        L.core = WHITE;
        L.glow = k->kind == RK_BOOST ? rgb(150, 232, 255) : r->pass_perfect ? GOLD_GLOW : rgb(226, 240, 255);
    }
    if (i == r->miss_ring && r->miss_t < MISS_T && !L.next) {
        // a missed gate greys out and sinks away
        L.core = rgb(150, 156, 168);
        L.fade = 0.8f * (1.0f - r->miss_t / MISS_T);
        L.drop = 6.0f * r->miss_t * r->miss_t;
    }
    return L;
}

static void ring_mtx(Mtx m, const GlRing* k, float drop) {
    V3 a = k->a, n = k->n, c = v3_cross(a, n);
    float s = k->radius;
    m[0][0] = a.x * s; m[0][1] = n.x * s; m[0][2] = c.x * s; m[0][3] = k->pos.x;
    m[1][0] = a.y * s; m[1][1] = n.y * s; m[1][2] = c.y * s; m[1][3] = k->pos.y - drop;
    m[2][0] = a.z * s; m[2][1] = n.z * s; m[2][2] = c.z * s; m[2][3] = k->pos.z;
}

static bool ring_shown(const GlView* v, const GlRacer* r, int i, float* dist) {
    const GlRing* k = &gC.ring[i];
    *dist = v3_dist(s_eye, k->pos);
    if (*dist > v->camera.zfar * 0.85f || !visible(k->pos, k->radius * 1.6f + 1.0f)) return false;
    // quadrants only show the next few gates; the shared map shows the rest
    return g.nviews <= 2 || (i - r->next_ring + gC.nrings) % gC.nrings <= 2 || (i == r->last_ring && r->pass_t < FLASH_T);
}

// enamelled hoops: mostly their own color, so one seen from its shaded side still reads as gold
static void ring_light(bool on) {
    static V3 dir;
    static GXColor sun, amb;
    if (on) {
        gfx_sun_get(&dir, &sun, &amb);
        gfx_sun(dir, color_scale(sun, 0.42f), rgb(196, 190, 184));
    } else {
        gfx_sun(dir, sun, amb);
    }
}

static void ring_solid(const GlRing* k, const RingLook* L, float dist) {
    // as many segments as it takes to look round at this size on screen
    float px = k->radius / maxf(dist * s_px, 0.001f);
    int lod = px > 130.0f ? 0 : px > 54.0f ? 1 : px > 20.0f ? 2 : 3;
    Mtx m;
    ring_mtx(m, k, L->drop);
    gfx_gloss(0.4f * smoothstep(24.0f, 60.0f, px));
    gfx_draw_soft(k->kind == RK_FINISH ? s_ring_fin[lod > 0] : s_ring[lod], m, with_alpha(L->core, L->fade));
    gfx_gloss(0);
}

static void draw_rings(const GlView* v) {
    const GlRacer* r = &g.r[v->racer];
    ring_light(true);
    for (int i = 0; i < gC.nrings; i++) {
        float d;
        if (!ring_shown(v, r, i, &d)) continue;
        RingLook L = ring_look(r, i);
        // the hoop itself flashes for two frames, then only its light is left
        if (L.fade < 1.0f || (L.flash && r->pass_t >= 2.0f * DT)) continue;
        ring_solid(&gC.ring[i], &L, d);
    }
    ring_light(false);
}

// soft light on the ellipse a hoop makes on screen, so it is whole from any side. sweep: a brighter arc going round
static void hoop_glow(const GlRing* k, float R, float half, GXColor c, float alpha, float sweep) {
    enum { N = 48 };
    int n = g.nviews > 2 ? 24 : N;
    float x[N], y[N], d[N], mx = 0, my = 0, near = 1e9f;
    for (int i = 0; i < n; i++) {
        float a = TAU_F * i / n;
        V3 p = v3_add(k->pos, v3_add(v3_scale(k->a, cosf(a) * R), v3_scale(k->b, sinf(a) * R)));
        guVector o;
        guVecMultiply(s_view, &p, &o);
        d[i] = -o.z;
        near = minf(near, d[i]);
        if (near < 1.0f) return;
        mx += x[i] = o.x / d[i];
        my += y[i] = o.y / d[i];
    }
    alpha *= smoothstep(1.0f, 4.0f, near);
    mx /= n;
    my /= n;
    float xx = 0, xy = 0, yy = 0;
    for (int i = 0; i < n; i++) {
        float u = x[i] - mx, v = y[i] - my;
        xx += u * u; xy += u * v; yy += v * v;
    }
    float mid = (xx + yy) / n, dif = (xx - yy) / n, off = 2.0f * xy / n, root = sqrtf(dif * dif + off * off);
    float ra = maxf(sqrtf(mid + root), 1e-4f), rb = maxf(sqrtf(maxf(mid - root, 0)), 1e-4f);
    float th = 0.5f * atan2f(off, dif), ct = cosf(th), st = sinf(th);
    for (int in = 0; in < 2; in++) {
        gfx_count((u32)(n * 2), 0);
        GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, (u16)((n + 1) * 2));
        for (int j = 0; j <= n; j++) {
            int i = j % n;
            float w = half / d[i], wb = in ? minf(w, rb) : w, s = in ? -1.0f : 1.0f, t = 0.5f + 0.5f * cosf(TAU_F * i / n - g.t * 2.4f);
            float u = x[i] - mx, v = y[i] - my, pa = (u * ct + v * st) * (1.0f + s * minf(w, in ? ra : w) / ra), pb = (v * ct - u * st) * (1.0f + s * wb / rb);
            GXColor col = with_alpha(c, alpha * (1.0f - sweep + sweep * t * t));
            // a tube's width further back, so the light never cuts into the hoop itself
            float z = d[i] + k->radius * 0.06f;
            GX_Position3f32(x[i] * z, y[i] * z, -z);
            GX_Color4u8(col.r, col.g, col.b, col.a);
            GX_TexCoord2f32(0.5f, 0.25f);
            GX_Position3f32((mx + pa * ct - pb * st) * z, (my + pa * st + pb * ct) * z, -z);
            GX_Color4u8(col.r, col.g, col.b, col.a);
            GX_TexCoord2f32(0.5f - 0.5f * wb / w, 0.25f);
        }
        GX_End();
    }
}

// a pass knocks a crown of light off the hoop. it flies on with the glider that went through
#define CROWN_T 0.5f
static void draw_crowns(const GlView* v) {
    direct_begin(&s_tex_edge, BLEND_ALPHA);
    for (int i = 0; i < g.n; i++) {
        const GlRacer* r = &g.r[i];
        bool own = i == v->racer;
        if (r->last_ring < 0 || r->pass_t >= CROWN_T || (g.nviews > 2 && !own)) continue;
        const GlRing* k = &gC.ring[r->last_ring];
        if (v3_dist(s_eye, k->pos) > 120.0f) continue;
        int n = g.nviews > 1 ? 10 : r->pass_perfect ? 26 : 18;
        float life = 1.0f - r->pass_t / CROWN_T;
        GXColor c = k->kind == RK_BOOST ? rgb(150, 232, 255) : r->pass_perfect ? GOLD_GLOW : rgb(238, 246, 255);
        for (int j = 0; j < n; j++) {
            // a spread of speeds from the golden ratio, so the crown breaks up as it goes
            float h = fmodf(j * 0.618f, 1.0f), a = TAU_F * (j + 0.4f * h) / n, along = 0.35f + 0.5f * h, outw = 2.0f + 6.0f * h;
            V3 radial = v3_add(v3_scale(k->a, cosf(a)), v3_scale(k->b, sinf(a)));
            V3 vel = v3_add(v3_scale(r->pass_vel, along), v3_scale(radial, outw)), at = v3_add(k->pos, v3_scale(radial, k->radius));
            float t = r->pass_t, back = maxf(t - 0.05f, 0);
            V3 p[2] = {v3_add(v3_add(at, v3_scale(vel, t)), v3(0, -5.0f * t * t, 0)), v3_add(v3_add(at, v3_scale(vel, back)), v3(0, -5.0f * back * back, 0))};
            float near = smoothstep(1.5f, 5.0f, v3_dist(p[0], s_eye)), w[2] = {0.085f, 0.02f};
            GXColor col[2] = {with_alpha(c, life * near), with_alpha(c, 0)};
            strip(p, w, col, 2, LANE_GLOW);
        }
    }
    direct_end();
}

// everything see-through about the hoops. drawn after the sea, or the water paints over it
static void draw_ring_fx(const GlView* v) {
    const GlRacer* r = &g.r[v->racer];
    for (int i = 0; i < gC.nrings; i++) {
        float d;
        if (!ring_shown(v, r, i, &d)) continue;
        const GlRing* k = &gC.ring[i];
        RingLook L = ring_look(r, i);
        if (L.fade < 1.0f) {
            gfx_blend(BLEND_ALPHA);
            gfx_depth(true, false);
            ring_light(true);
            ring_solid(k, &L, d);
            ring_light(false);
            gfx_depth(true, true);
            gfx_blend(BLEND_OFF);
            continue;
        }
        if (k->kind == RK_BOOST && !L.flash && d < 200.0f) {
            direct_begin(&s_tex_chev, BLEND_ALPHA);
            float scroll = fmodf(g.t * 1.5f, 1.0f);
            oquad(k->pos, v3_scale(k->a, k->radius * 0.55f), v3_scale(k->b, k->radius * 0.55f), with_alpha(rgb(190, 240, 255), L.next ? 0.85f : 0.4f),
                  0, scroll, 1, scroll + 1);
            direct_end();
        }
        if (!L.next && !L.flash) continue;
        direct_begin(&s_tex_edge, BLEND_ALPHA);
        if (L.flash) {
            // the pass plays out ahead of the camera and is gone before it flies through the gate
            float p = r->pass_t / FLASH_T, cam = saturate((-v3_dot(v3_sub(s_eye, k->pos), k->n) - 1.5f) / 4.0f);
            float R = k->radius * (1.0f + 0.45f * ease_out_cubic(p)), out = (1.0f - p) * (1.0f - p) * cam;
            hoop_glow(k, R, k->radius * (0.16f + 0.12f * p), L.glow, 0.9f * out, 0);
            if (g.nviews == 1) hoop_glow(k, R, k->radius * 0.45f, WHITE, 0.35f * out, 0);
        } else {
            // far away the light keeps a few pixels of width, and a beam stands over the hoop
            float pulse = 0.5f + 0.5f * sinf(g.t * 4.0f), wide = maxf(k->radius * 0.3f, d * 0.014f);
            hoop_glow(k, k->radius, wide * 1.7f, GOLD_HAZE, 0.34f + 0.1f * pulse, 0);
            hoop_glow(k, k->radius, wide, L.glow, 0.8f, 0.35f);
            float far = saturate((d - 60.0f) / 40.0f);
            if (far > 0) {
                V3 top = v3_add(k->pos, v3(0, k->radius, 0));
                V3 p[3] = {top, v3_add(top, v3(0, 14, 0)), v3_add(top, v3(0, 44, 0))};
                float bw = 0.5f + d * 0.008f, w[3] = {bw, bw * 0.8f, bw * 0.3f};
                GXColor c[3] = {with_alpha(L.glow, 0.7f * far), with_alpha(L.glow, 0.42f * far), with_alpha(L.glow, 0)};
                strip(p, w, c, 3, LANE_GLOW);
            }
        }
        direct_end();
    }
}

// ---------------------------------------------------------------- racers

// ghosts: only the rivals the chase camera flies through, which fade out and so come after the sea
static void draw_racers(const GlView* v, bool ghosts) {
    for (int i = 0; i < g.n; i++) {
        GlRacer* r = &g.r[i];
        bool own = v->racer == i;
        float d = v3_dist(s_eye, r->pos), fade = own ? 1.0f : saturate((d - 3.0f) / 3.5f);
        if (fade <= 0.02f || (fade < 0.99f) != ghosts) continue;
        if (d > (g.nviews > 2 ? 80.0f : 380.0f) || !visible(v3_sub(r->pos, v3(0, 0.5f, 0)), 3.0f)) continue;
        Mtx gm, pm;
        gl_glider_mtx(r, gm);
        if (ghosts) { gfx_blend(BLEND_ALPHA); gfx_depth(true, false); }
        gfx_draw_tex(s_sail[i], gm, &s_tex_fabric, with_alpha(WHITE, fade), false);
        if (own || d < (g.nviews > 2 ? 40.0f : 120.0f)) gfx_draw_soft(s_frame, gm, with_alpha(WHITE, fade));
        if (ghosts) { gfx_blend(BLEND_OFF); gfx_depth(true, true); }
        // the pilot is a few pixels tall at range in split screen; the sail carries the read
        float reach = g.nviews > 2 ? 26.0f : g.nviews == 2 ? 60.0f : 140.0f;
        if (fade < 0.6f || (d > reach && !own)) continue;
        gl_peb_mtx(r, gm, pm);
        int lod = peb_lod_for(v3_sub(r->pos, v3(0, 1, 0)));
        if (own && d < 16.0f) lod = 0;
        // a split view shows the pilot a few dozen pixels tall: medium detail reads the same
        if (g.nviews > 2) lod = own ? 1 : 2;
        else if (g.nviews == 2 && lod == 0) lod = 1;
        peb_draw_lod(&g.peb[i], &r->pose, pm, lod);
    }
}

// smooth curve through the scarf's chain, with folds of light and shade running down the cloth
static void draw_scarf(const GlRacer* r, GXColor c) {
    enum { SUB = 3, N = (GL_SCARF_N - 1) * SUB + 1 };
    V3 p[N];
    float w[N];
    GXColor col[N];
    for (int i = 0; i < N; i++) {
        int k = i / SUB, last = GL_SCARF_N - 1;
        float t = (float)(i % SUB) / SUB, u = (float)i / (N - 1);
        V3 p0 = r->scarf[k > 0 ? k - 1 : 0], p1 = r->scarf[k], p2 = r->scarf[k < last ? k + 1 : last], p3 = r->scarf[k + 2 < last ? k + 2 : last];
        V3 m1 = v3_scale(v3_sub(p2, p0), 0.5f), m2 = v3_scale(v3_sub(p3, p1), 0.5f);
        float t2 = t * t, t3 = t2 * t;
        p[i] = v3_add(v3_add(v3_scale(p1, 2 * t3 - 3 * t2 + 1), v3_scale(m1, t3 - 2 * t2 + t)), v3_add(v3_scale(p2, -2 * t3 + 3 * t2), v3_scale(m2, t3 - t2)));
        float fold = sinf(u * 11.0f - r->flutter * 14.0f);
        w[i] = (0.045f + 0.03f * u) * (0.86f + 0.14f * fold);
        col[i] = color_scale(c, 0.86f + 0.2f * fold * (0.3f + 0.7f * u));
    }
    strip(p, w, col, N, LANE_CLOTH);
}

// harness straps and the rigging wires: hairlines that stay smooth at any size
static void draw_rigging(const GlRacer* r, float alpha) {
    static const GXColor WEB = {44, 48, 60, 255}, STEEL = {150, 158, 172, 255};
    Mtx gm, pm, bm;
    gl_glider_mtx(r, gm);
    gl_peb_mtx(r, gm, pm);
    gl_body_mtx(r, pm, bm);
    V3 hang = mtx_apply(gm, GL_HANGPT), chest = mtx_apply(bm, v3(0, 0.17f, -0.085f)), hips = mtx_apply(bm, v3(0, 0.01f, -0.085f));
    V3 ring = v3_lerp(hang, v3_lerp(chest, hips, 0.5f), 0.68f);
    line3(hang, ring, 0.013f, WEB);
    line3(ring, chest, 0.01f, WEB);
    line3(ring, hips, 0.01f, WEB);
    GXColor wire = with_alpha(STEEL, 0.75f * alpha);
    if (wire.a < 4) return;
    V3 top = mtx_apply(gm, KINGPOST), nose = mtx_apply(gm, NOSE), tail = mtx_apply(gm, TAIL);
    for (int s = -1; s <= 1; s += 2) {
        V3 le = mtx_apply(gm, v3(s * TIP.x * 0.6f, lerpf(NOSE.y, TIP.y, 0.6f), lerpf(NOSE.z, TIP.z, 0.6f)));
        V3 corner = mtx_apply(gm, v3(s * GL_BAR_W, GL_BAR.y, GL_BAR.z));
        line3(top, le, 0.006f, wire);
        line3(corner, le, 0.006f, wire);
        line3(corner, nose, 0.006f, wire);
        line3(corner, tail, 0.006f, wire);
    }
}

static void draw_racer_fx(const GlView* v) {
    bool split = g.nviews > 2;
    direct_begin(&s_tex_edge, BLEND_ALPHA);
    for (int i = 0; i < g.n; i++) {
        GlRacer* r = &g.r[i];
        bool own = i == v->racer;
        float d = v3_dist(s_eye, r->pos);
        if (d > (split ? 45.0f : 100.0f) || (!own && d < 4.5f) || !visible(r->pos, 4.0f)) continue;
        if (split && !own) continue;
        if (d < 30.0f) draw_rigging(r, 1.0f - smoothstep(10.0f, 20.0f, d));
        GXColor sc = PLAYER_COLORS[i];
        if (r->perfect_chain >= 3) sc = color_lerp(sc, GOLD, 0.5f + 0.5f * sinf(g.t * 6.0f));
        draw_scarf(r, sc);
        float flow = r->perfect_chain >= 3 ? 1.0f : 0.0f;
        float vis = saturate((r->speed - 23.0f) / 9.0f) * 0.55f + r->boost_vis * 0.5f + r->draft * 0.35f + flow * 0.4f;
        if (vis <= 0.02f || r->trail_count < 3) continue;
        GXColor tc = flow > 0 ? GOLD : WHITE;
        for (int s = 0; s < 2; s++) {
            V3 p[GL_TRAIL_N];
            float w[GL_TRAIL_N];
            GXColor c[GL_TRAIL_N];
            int n = r->trail_count;
            for (int k = 0; k < n; k++) {
                float u = (float)k / (n - 1);
                p[k] = r->trail[s][(r->trail_head - 1 - k + GL_TRAIL_N * 2) % GL_TRAIL_N];
                w[k] = 0.05f + 0.05f * u;
                // thins out toward its end and never streaks across the lens
                c[k] = with_alpha(tc, minf(vis, 1.0f) * 0.85f * (1.0f - u) * smoothstep(1.5f, 5.0f, v3_dist(p[k], s_eye)));
            }
            strip(p, w, c, n, LANE_GLOW);
        }
    }
    direct_end();
}

static void draw_shadows(void) {
    for (int i = 0; i < g.n; i++) {
        GlRacer* r = &g.r[i];
        if (g.nviews > 2 && v3_dist(s_eye, r->pos) > 40.0f) continue;
        float gy = gl_ground(r->pos.x, r->pos.z);
        float alt = r->pos.y - gy;
        if (alt > 30.0f) continue;
        float k = 1.0f - alt / 30.0f;
        gfx_shadow_blob(v3(r->pos.x, gy + (gy <= 0.01f ? 0.12f : 0.02f), r->pos.z), 1.6f + 1.2f * k, 0.5f * k);
    }
}

// ---------------------------------------------------------------- course props

static V3 star_pos(const GlStar* st) { return v3_add(st->pos, v3(0, sinf(g.t * 2.0f + st->phase) * 0.25f, 0)); }

// true if the star is there to be seen by this view; stars a pilot already banked stay taken
static bool star_shown(const GlView* v, int s) {
    const GlStar* st = &gC.star[s];
    if (st->respawn > 0 || v3_dist(s_eye, st->pos) > 200.0f || !visible(st->pos, 4.0f)) return false;
    return !(gl_star_hunt() && (g.r[v->racer].star_mask >> s) & 1);
}

static void draw_stars(const GlView* v) {
    if (g.nviews > 2) return;   // quadrants: stars stay on the shared map only
    gfx_gloss(0.5f);
    for (int s = 0; s < gC.nstar; s++) {
        if (!star_shown(v, s)) continue;
        Mtx m;
        mtx_trs(m, star_pos(&gC.star[s]), g.t * 2.0f + gC.star[s].phase, v3(1.25f, 1.25f, 1.25f));
        gfx_draw_unlit(s_star, m, WHITE);
    }
    gfx_gloss(0);
}

static void draw_star_glow(const GlView* v) {
    if (g.nviews > 2) return;
    int live = 0;
    for (int s = 0; s < gC.nstar; s++) live += star_shown(v, s);
    if (!live) return;
    bb_begin(NULL, BLEND_ALPHA, live);
    for (int s = 0; s < gC.nstar; s++) {
        if (!star_shown(v, s)) continue;
        float pulse = 0.5f + 0.5f * sinf(g.t * 4.0f + gC.star[s].phase);
        bb(star_pos(&gC.star[s]), 4.6f + 0.6f * pulse, rgba(255, 238, 186, (u8)(96 + 40 * pulse)));
    }
    bb_end();
}

static void draw_updrafts(void) {
    if (g.nviews > 2) return;   // quadrants: the course climbs without needing to see the thermal
    for (int u = 0; u < gC.nup; u++) {
        const GlUpdraft* up = &gC.up[u];
        float dist = v3_dist_xz(s_eye, up->base), H = up->top - up->base.y;
        if (dist > 260.0f || !visible(v3_add(up->base, v3(0, H * 0.5f, 0)), H * 0.5f + up->radius)) continue;
        // fade out as the camera flies into the thermal so it never smears across the view
        float near = smoothstep(up->radius * 0.8f, up->radius * 2.6f, dist);
        if (near < 0.02f) continue;
        // wisps climb out of nothing at the foot of the thermal and dissolve at its top
        direct_begin(&s_tex_edge, BLEND_ALPHA);
        enum { WISPS = 5, WN = 16 };
        for (int h = 0; h < WISPS; h++) {
            V3 p[WN];
            float w[WN], ph = fmodf(g.t * 0.22f + h * (1.0f / WISPS), 1.0f) * 1.36f - 0.36f;
            GXColor c[WN];
            for (int k = 0; k < WN; k++) {
                float q = (float)k / (WN - 1), y = ph + q * 0.36f, a = g.t * 1.7f + h * 2.4f + q * 4.6f;
                float rr = up->radius * (0.4f + 0.14f * sinf(h * 1.7f + q * 3.0f));
                p[k] = v3(up->base.x + cosf(a) * rr, up->base.y + H * y, up->base.z + sinf(a) * rr);
                w[k] = 0.1f + 0.12f * sinf(PI_F * q);
                c[k] = rgba(240, 249, 255, (u8)(150 * near * sinf(PI_F * q) * smoothstep(0.02f, 0.2f, y) * (1.0f - smoothstep(0.75f, 0.98f, y))));
            }
            strip(p, w, c, WN, LANE_GLOW);
        }
        direct_end();
        int motes = 28;
        bb_begin(NULL, BLEND_ALPHA, motes);
        for (int j = 0; j < motes; j++) {
            float ph = j * 0.618f;
            float y = fmodf(g.t * 6.0f + ph * H * 1.7f, H);
            float a = g.t * 2.3f + j * 1.3f;
            float rr = up->radius * (0.2f + 0.6f * fmodf(ph * 7.3f, 1.0f));
            float fade = smoothstep(0, 2.0f, y) * (1.0f - smoothstep(H - 4.0f, H, y));
            float tw = 0.6f + 0.4f * sinf(g.t * 9.0f + j * 2.3f);
            bb(v3(up->base.x + cosf(a) * rr, up->base.y + y, up->base.z + sinf(a) * rr), 0.32f, rgba(240, 249, 255, (u8)(170 * fade * tw * near)));
        }
        bb_end();
    }
}

static void draw_crowd(void) {
    if (!gC.ncrowd || g.nviews > 1 || v3_dist(s_eye, gC.lighthouse) > 55.0f) return;
    int n = peb_sample_count();
    for (int k = 0; k < gC.ncrowd; k++) {
        PebPose pose;
        pose_reset(&pose);
        bool cheer = g.crowd_cheer > 0;
        pose.anim = cheer ? ((k & 1) ? PEB_CHEER : PEB_CELEBRATE) : ((k % 3) ? PEB_WAVE : PEB_IDLE);
        pose.t = g.t + k * 0.37f;
        pose.face = cheer ? FACE_HAPPY : FACE_AUTO;
        Mtx m;
        mtx_trs(m, gC.crowd_pos[k], gC.crowd_yaw[k], v3(1, 1, 1));
        V3 p = gC.crowd_pos[k];
        if (!visible(v3_add(p, v3(0, 0.5f, 0)), 1.0f)) continue;
        gfx_shadow_blob(p, 0.45f, 0.45f);
        // spectators are glimpsed at speed: never full detail, far lod past 15 units
        int lod = v3_dist(s_eye, p) > 15.0f ? 2 : 1;
        peb_draw_lod(peb_sample((k * 7 + 3) % (n > 0 ? n : 1)), &pose, m, lod > peb_lod_for(p) ? lod : peb_lod_for(p));
    }
}

// ---------------------------------------------------------------- view

void gl_draw_view(int vi) {
    GlView* v = &g.view[vi];
    gfx_viewport(v->x, v->y, v->w, v->h);
    gfx_camera(&v->camera);
    gfx_view_mtx(s_view);
    s_eye = v->camera.eye;
    frustum_setup(v);
    // glide_noworld=1 skips the island so budget runs can isolate glide's own cost
    static int noworld = -1;
    if (noworld < 0) noworld = test_get_int("glide_noworld", 0);
    world_draw_sky();
    if (!noworld) world_draw_island();
    draw_crowd();
    draw_racers(v, false);
    draw_stars(v);
    draw_rings(v);
    world_draw_sea(0);
    // everything soft or see-through comes after the sea, which would paint over it
    draw_shadows();
    draw_updrafts();
    draw_star_glow(v);
    draw_ring_fx(v);
    draw_crowns(v);
    draw_racers(v, true);
    draw_racer_fx(v);
    fx_draw();

    // stash projections for the 2d pass
    const GlRacer* r = &g.r[v->racer];
    const GlRing* k = &gC.ring[r->next_ring];
    V3 aim = k->pos;
    float x, y;
    v->ring_on = gfx_project(aim, &x, &y);
    v->ring_x = x;
    v->ring_y = y;
    v->ring_dist = v3_dist(r->pos, k->pos);
    if (!v->ring_on) {
        guVector o;
        guVecMultiply(s_view, &aim, &o);
        v->ring_x = v->x + v->w * 0.5f - o.x * 1000.0f;
        v->ring_y = v->y + v->h * 0.5f + o.y * 1000.0f;
    }
    for (int i = 0; i < g.n; i++) {
        v->tag_on[i] = false;
        if (i == v->racer) continue;
        if (v3_dist(s_eye, g.r[i].pos) > 140.0f) continue;
        v->tag_on[i] = gfx_project(v3_add(g.r[i].pos, v3(0, 0.9f, 0)), &v->tag_x[i], &v->tag_y[i]);
    }
}
