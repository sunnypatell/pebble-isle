// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// render: glider/ring/star meshes, chase cameras and the per-view 3d pass
#include "glide_int.h"
#include "../../core/crowd.h"
#include "../../core/fx.h"
#include "../../core/mem.h"
#include "../../core/test.h"


static Mesh* s_sail[MAX_PLAYERS];
static Mesh *s_frame, *s_ring_hi, *s_ring_lo, *s_ring_thin, *s_ring_glow, *s_ring_fin, *s_star, *s_column;
static Texture s_tex_chev, s_tex_fabric, s_tex_shock;
static bool s_tex_ok;
static Mtx s_view;
static V3 s_eye;
// view frustum for sphere tests: geometry behind or beside the camera still costs triangles
static V3 s_cf, s_cr, s_cu;
static float s_tx, s_ty, s_sx, s_sy, s_far;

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
static const GXColor GOLD = {255, 214, 110, 255};
static const GXColor GOLD_GLOW = {255, 176, 48, 255};
static const GXColor CYAN = {41, 182, 236, 255};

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
    return mb_end(0);
}

static void tube(V3 a, V3 b, float r, GXColor c) {
    V3 d = v3_sub(b, a);
    V3 dn = v3_norm(d);
    V3 e1 = fabsf(dn.y) < 0.9f ? v3_norm(v3_cross(dn, v3(0, 1, 0))) : v3_norm(v3_cross(dn, v3(1, 0, 0)));
    V3 e2 = v3_cross(e1, dn);
    Mtx m;
    m[0][0] = e1.x * r; m[0][1] = d.x; m[0][2] = e2.x * r; m[0][3] = a.x;
    m[1][0] = e1.y * r; m[1][1] = d.y; m[1][2] = e2.y * r; m[1][3] = a.y;
    m[2][0] = e1.z * r; m[2][1] = d.z; m[2][2] = e2.z * r; m[2][3] = a.z;
    mb_cylinder(m, 6, false, c);
}

static Mesh* build_frame(void) {
    mb_begin(0);
    V3 nose = v3(0, 0.17f, 1.2f);
    tube(nose, v3(2.42f, 0.03f, -0.6f), 0.045f, CARBON);
    tube(nose, v3(-2.42f, 0.03f, -0.6f), 0.045f, CARBON);
    tube(v3(0, 0.1f, 1.18f), v3(0, 0.12f, -0.78f), 0.04f, CARBON);
    tube(v3(0, 0.26f, 0.16f), v3(0, 0.62f, 0.06f), 0.028f, CARBON);
    tube(v3(0, 0.62f, 0.06f), v3(1.3f, 0.12f, -0.15f), 0.008f, ALLOY);
    tube(v3(0, 0.62f, 0.06f), v3(-1.3f, 0.12f, -0.15f), 0.008f, ALLOY);
    tube(v3(0, 0.06f, 0.2f), v3(0.58f, -1.14f, 0.5f), 0.028f, ALLOY);
    tube(v3(0, 0.06f, 0.2f), v3(-0.58f, -1.14f, 0.5f), 0.028f, ALLOY);
    tube(v3(0.62f, -1.14f, 0.5f), v3(-0.62f, -1.14f, 0.5f), 0.032f, CARBON);
    tube(v3(0, 0.08f, 0.1f), v3(0, -0.22f, 0.08f), 0.022f, CARBON);
    return mb_end(0);
}

// torus around the y axis built slice by slice so the finish hoop gets crisp checker blocks
static Mesh* build_checker_torus(float R, float r, int su, int sv) {
    mb_begin(0);
    for (int i = 0; i < su; i++) {
        GXColor c = (i & 1) ? rgb(36, 40, 56) : rgb(248, 248, 250);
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
    return mb_end(0);
}

static Mesh* build_star(void) {
    mb_begin(MB_FLAT);
    V3 rim[10];
    for (int i = 0; i < 10; i++) {
        float a = TAU_F * i / 10, rr = (i & 1) ? 0.44f : 1.0f;
        rim[i] = v3(sinf(a) * rr, cosf(a) * rr, 0);
    }
    GXColor gold = rgb(255, 204, 72);
    V3 f = v3(0, 0, 0.3f), b = v3(0, 0, -0.3f);
    for (int i = 0; i < 10; i++) {
        V3 p = rim[i], q = rim[(i + 1) % 10];
        u16 a0 = mb_vert(f, v3(0, 0, 1), gold), a1 = mb_vert(p, v3(0, 0, 1), gold), a2 = mb_vert(q, v3(0, 0, 1), gold);
        if (v3_cross(v3_sub(p, f), v3_sub(q, f)).z > 0) mb_tri(a0, a1, a2); else mb_tri(a0, a2, a1);
        u16 c0 = mb_vert(b, v3(0, 0, -1), gold), c1 = mb_vert(p, v3(0, 0, -1), gold), c2 = mb_vert(q, v3(0, 0, -1), gold);
        if (v3_cross(v3_sub(p, b), v3_sub(q, b)).z < 0) mb_tri(c0, c1, c2); else mb_tri(c0, c2, c1);
    }
    return mb_end(0);
}

// open cylinder whose alpha fades at both ends (updraft light column)
static Mesh* build_column(void) {
    mb_begin(0);
    static const float H[4] = {0, 0.15f, 0.7f, 1.0f}, A[4] = {0, 1, 1, 0};
    const int seg = 16;
    u16 base = mb_count();
    for (int k = 0; k < 4; k++)
        for (int i = 0; i <= seg; i++) {
            float a = TAU_F * i / seg;
            V3 n = v3(sinf(a), 0, cosf(a));
            mb_vert(v3(n.x, H[k], n.z), n, rgba(255, 255, 255, (u8)(A[k] * 255)));
        }
    for (int k = 0; k < 3; k++)
        for (int i = 0; i < seg; i++) {
            u16 a = base + k * (seg + 1) + i, b = a + seg + 1;
            mb_quad(a, a + 1, b + 1, b);
        }
    return mb_end(0);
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
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float dx = (x + 0.5f) / 32.0f - 1, dy = (y + 0.5f) / 32.0f - 1, r = sqrtf(dx * dx + dy * dy);
            float edge = 1.0f - smoothstep(0.0f, 0.06f, fabsf(r - 0.9f));
            float trail = smoothstep(0.55f, 0.9f, r) * (1.0f - smoothstep(0.9f, 0.93f, r)) * 0.35f;
            u8* q = px + (y * 64 + x) * 4;
            q[0] = q[1] = q[2] = 255;
            q[3] = (u8)(saturate(maxf(edge, trail)) * 255);
        }
    tex_create(&s_tex_shock, 64, 64, px, GX_TF_IA8, false, true);
    s_tex_ok = true;
}

void gl_render_init(void) {
    for (int i = 0; i < g.n; i++) {
        GXColor accent = color_lerp(PLAYER_COLORS_DARK[i], rgb(30, 34, 48), 0.4f);
        s_sail[i] = build_sail(PLAYER_COLORS[i], accent);
    }
    s_frame = build_frame();
    mb_begin(0); mb_torus(NULL, 1.0f, 0.055f, 36, 8, WHITE); s_ring_hi = mb_end(0);
    mb_begin(0); mb_torus(NULL, 1.0f, 0.055f, 16, 4, WHITE); s_ring_lo = mb_end(0);
    mb_begin(0); mb_torus(NULL, 1.0f, 0.022f, 32, 4, WHITE); s_ring_thin = mb_end(0);
    mb_begin(0); mb_torus(NULL, 1.0f, 0.17f, 24, 5, WHITE); s_ring_glow = mb_end(0);
    s_ring_fin = build_checker_torus(1.0f, 0.07f, 40, 6);
    s_star = build_star();
    s_column = build_column();
    build_textures();
}

void gl_render_free(void) {
    for (int i = 0; i < MAX_PLAYERS; i++) { mesh_free(s_sail[i]); s_sail[i] = NULL; }
    mesh_free(s_frame); mesh_free(s_ring_hi); mesh_free(s_ring_lo); mesh_free(s_ring_thin); mesh_free(s_ring_glow); mesh_free(s_ring_fin);
    mesh_free(s_star); mesh_free(s_column);
    s_frame = s_ring_hi = s_ring_lo = s_ring_thin = s_ring_glow = s_ring_fin = s_star = s_column = NULL;
    if (s_tex_ok) { pi_free(s_tex_chev.data); pi_free(s_tex_fabric.data); pi_free(s_tex_shock.data); }
    s_tex_ok = false;
}

// ---------------------------------------------------------------- camera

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
    if (r->finished && g.race_t - r->finish_time > 1.2f) {
        // slow orbit while the pilot savours the finish
        float a = g.t * 0.2f + v->racer * 1.7f;
        eye_t = v3_add(r->pos, v3(cosf(a) * 9.0f, 2.4f, sinf(a) * 9.0f));
        look_t = v3_sub(r->pos, v3(0, 0.5f, 0));
    }
    if (snap) { c->eye = eye_t; c->look = look_t; }
    float er = r->finished ? 2.0f : 11.0f;
    c->eye = v3(approach(c->eye.x, eye_t.x, er), approach(c->eye.y, eye_t.y, er), approach(c->eye.z, eye_t.z, er));
    c->look = v3(approach(c->look.x, look_t.x, 15), approach(c->look.y, look_t.y, 15), approach(c->look.z, look_t.z, 15));
    // the lagging orbit can catch up with the pilot; never let the eye land on the sail
    V3 off = v3_sub(c->eye, r->pos);
    float od = v3_len(off), keep_d = r->finished ? 7.0f : 4.0f;
    if (od < keep_d) c->eye = v3_add(r->pos, od > 0.01f ? v3_scale(off, keep_d / od) : v3(0, keep_d, 0));
    float gy = gl_ground(c->eye.x, c->eye.z) + 1.4f;
    if (c->eye.y < gy) c->eye.y = gy;
    // never let the chase camera sit inside the lighthouse tower
    V3 lh = gC.lighthouse;
    float dx = c->eye.x - lh.x, dz = c->eye.z - lh.z, dl = sqrtf(dx * dx + dz * dz), keep = GL_LH_R + 1.8f;
    if (dl < keep && c->eye.y < lh.y + GL_LH_H + 1.0f) {
        float s = dl > 0.01f ? keep / dl : 1.0f;
        c->eye.x = lh.x + dx * s;
        c->eye.z = lh.z + (dl > 0.01f ? dz * s : keep);
    }

    float aspect = v->w / v->h;
    float base = 2.0f * atanf(tanf(29.5f * PI_F / 180.0f) * (16.0f / 9.0f) / aspect) * 180.0f / PI_F;
    base = clampf(base, 36.0f, 60.0f);
    if (g.nviews > 2) base -= 6.0f;   // quadrants: a tighter frustum lets the world cull more
    float want = base + spd * 6.0f + r->boost_vis * 9.0f + (r->boost_ring_t > 0 ? 4.0f : 0.0f);
    c->fov = snap ? base : approach(c->fov, want, 5.0f);
    c->shake = approach(c->shake, 0, 5.0f);
    c->kick = approach(c->kick, 0, 7.5f);

    V3 eye = c->eye, look = c->look;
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
    V3 sh = v3_scale(v3(sinf(t * 41.0f), sinf(t * 37.0f + 1.0f), sinf(t * 29.0f + 2.0f)), c->shake * 0.5f);
    eye = v3_add(eye, sh);
    V3 f = v3_norm(v3_sub(look, eye));
    V3 right = v3_norm(v3_cross(f, v3(0, 1, 0)));
    V3 up0 = v3_cross(right, f);
    float roll = r->finished ? 0 : r->bank * 0.3f * (1.0f - intro_k);
    c->up = v3_add(v3_scale(up0, cosf(roll)), v3_scale(right, sinf(roll)));
    v->camera.eye = eye;
    v->camera.target = look;
    v->camera.up = c->up;
    v->camera.fovy = c->fov + c->kick;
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

// camera-facing ribbon through points, width and color lerp from head to tail
static void ribbon(const V3* p, int n, float w0, float w1, GXColor c0, GXColor c1) {
    if (n < 2) return;
    gfx_count((u32)((n - 1) * 2), 0);
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, (u16)(n * 2));
    for (int k = 0; k < n; k++) {
        V3 a = p[k > 0 ? k - 1 : 0], b = p[k < n - 1 ? k + 1 : n - 1];
        V3 side = v3_cross(v3_sub(b, a), v3_sub(s_eye, p[k]));
        float l = v3_len(side);
        float t = (float)k / (n - 1);
        side = l > 1e-5f ? v3_scale(side, lerpf(w0, w1, t) / l) : v3(0, 0, 0);
        GXColor c = color_lerp(c0, c1, t);
        dv(v3_add(p[k], side), c, 0.5f, 0.5f);
        dv(v3_sub(p[k], side), c, 0.5f, 0.5f);
    }
    GX_End();
}

// ---------------------------------------------------------------- rings

typedef struct { GXColor core, glow; float scale, alpha, glow_a, drop; bool next, flash, hot; } RingLook;

static RingLook ring_look(const GlRacer* r, int i) {
    const GlRing* k = &gC.ring[i];
    RingLook L;
    int rel = (i - r->next_ring + gC.nrings) % gC.nrings;
    bool boost = k->kind == RK_BOOST, fin = k->kind == RK_FINISH;
    GXColor base = boost ? rgb(110, 212, 250) : rgb(236, 243, 250);
    L.core = base; L.glow = boost ? CYAN : rgb(150, 210, 255); L.scale = 1; L.alpha = 1; L.glow_a = 0; L.next = false; L.flash = false; L.hot = false; L.drop = 0;
    if (r->finished || g.ladder_done) {
        L.alpha = 0.4f;
    } else if (rel == 0) {
        float pulse = 0.5f + 0.5f * sinf(g.t * 5.0f);
        L.next = true;
        L.core = boost ? rgb(150, 230, 255) : fin ? WHITE : GOLD;
        L.glow = boost ? CYAN : GOLD_GLOW;
        L.glow_a = 0.34f + 0.16f * pulse;
    } else if (rel == 1) {
        L.glow_a = 0.14f;
    } else if (rel <= 3) {
        L.alpha = 0.8f;
        L.glow_a = 0.06f;
    } else {
        L.alpha = 0.42f;
    }
    if (i == r->last_ring && r->pass_t < 0.35f) {
        L.next = false;
        L.flash = true;
        if (r->pass_t < 2.0f * DT) {
            L.core = WHITE;
            L.alpha = 1.0f;
            L.glow = r->pass_perfect ? rgb(255, 240, 190) : WHITE;
            L.glow_a = r->pass_perfect ? 0.95f : 0.7f;
            L.hot = true;
        } else {
            float p = (r->pass_t - 2.0f * DT) / (0.35f - 2.0f * DT);
            L.scale = 1.0f + 0.35f * ease_out_cubic(p);
            L.alpha = 0;
            L.glow = r->pass_perfect ? GOLD_GLOW : rgb(205, 232, 255);
            L.glow_a = (r->pass_perfect ? 0.9f : 0.7f) * powf(1.0f - p, 1.5f);
            L.hot = false;
        }
    }
    if (i == r->miss_ring && r->miss_t < 0.8f && i != r->next_ring) {
        // a missed gate greys out and sinks away
        L.core = rgb(150, 156, 168);
        L.alpha = 0.7f * (1.0f - r->miss_t / 0.8f);
        L.glow_a = 0;
        L.next = false;
        L.drop = 6.0f * r->miss_t * r->miss_t;
    }
    return L;
}

static float s_drop;
static void ring_mtx(Mtx m, const GlRing* k, float s) {
    V3 a = k->a, n = k->n, c = v3_cross(a, n);
    m[0][0] = a.x * s; m[0][1] = n.x * s; m[0][2] = c.x * s; m[0][3] = k->pos.x;
    m[1][0] = a.y * s; m[1][1] = n.y * s; m[1][2] = c.y * s; m[1][3] = k->pos.y - s_drop;
    m[2][0] = a.z * s; m[2][1] = n.z * s; m[2][2] = c.z * s; m[2][3] = k->pos.z;
}

static void draw_rings(const GlView* v) {
    const GlRacer* r = &g.r[v->racer];
    int order[GL_MAX_RINGS], n = 0;
    float dist[GL_MAX_RINGS];
    RingLook look[GL_MAX_RINGS];
    for (int i = 0; i < gC.nrings; i++) {
        dist[i] = v3_dist(s_eye, gC.ring[i].pos);
        look[i] = ring_look(r, i);
        if (dist[i] > v->camera.zfar * 0.85f || (look[i].alpha <= 0.01f && !look[i].flash)) continue;
        if (look[i].flash && dist[i] < 6.0f && !look[i].hot) continue;
        if (!look[i].next && !look[i].flash && !visible(gC.ring[i].pos, gC.ring[i].radius * 1.2f + 1.0f)) continue;
        // quadrants only show the next few gates; the shared map shows the rest
        int rel = (i - r->next_ring + gC.nrings) % gC.nrings;
        if (g.nviews > 2 && rel > 2 && !(i == r->last_ring && r->pass_t < 0.45f)) continue;
        if (g.nviews > 2 && look[i].alpha < 0.5f && dist[i] > 90.0f) continue;
        order[n++] = i;
    }
    for (int a = 1; a < n; a++)
        for (int b = a; b > 0 && dist[order[b]] > dist[order[b - 1]]; b--) { int t = order[b]; order[b] = order[b - 1]; order[b - 1] = t; }
    float lod = g.nviews > 2 ? 35.0f : g.nviews == 2 ? 50.0f : 70.0f;
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1) { gfx_blend(BLEND_ALPHA); gfx_depth(true, false); }
        for (int q = 0; q < n; q++) {
            int i = order[q];
            const RingLook* L = &look[i];
            bool opaque = L->alpha >= 0.99f;
            if (opaque != (pass == 0) || (L->flash && !L->hot)) continue;
            const GlRing* k = &gC.ring[i];
            Mtx m;
            s_drop = L->drop;
            ring_mtx(m, k, k->radius * L->scale);
            s_drop = 0;
            const Mesh* mesh = k->kind == RK_FINISH ? s_ring_fin : (dist[i] > lod || g.nviews > 2) ? s_ring_lo : s_ring_hi;
            GXColor tint = k->kind == RK_FINISH && !L->next ? WHITE : L->core;
            gfx_draw_soft(mesh, m, with_alpha(tint, L->alpha));
        }
    }
    gfx_blend(BLEND_ADD);
    gfx_depth(true, false);
    for (int q = 0; q < n; q++) {
        int i = order[q];
        if (look[i].glow_a <= 0.01f || dist[i] > 240.0f) continue;
        if (g.nviews > 1 && look[i].glow_a < 0.3f && !look[i].flash) continue;
        const GlRing* k = &gC.ring[i];
        float ga = look[i].glow_a;
        // pass effects play out ahead of the camera and are gone before it flies through the gate
        if (look[i].flash) ga *= saturate((-v3_dot(v3_sub(s_eye, k->pos), k->n) - 1.5f) / 4.0f);
        if (ga <= 0.01f) continue;
        Mtx m;
        ring_mtx(m, k, k->radius * look[i].scale);
        gfx_draw_unlit(look[i].flash && !look[i].hot ? s_ring_thin : s_ring_glow, m, with_alpha(look[i].glow, ga));
    }
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);

    if (r->last_ring >= 0 && r->pass_t < 0.3f) {
        const GlRing* k = &gC.ring[r->last_ring];
        float cam = saturate((-v3_dot(v3_sub(s_eye, k->pos), k->n) - 1.5f) / 4.0f);
        float p = r->pass_t / 0.3f, sz = k->radius * (1.05f + 1.4f * ease_out_cubic(p));
        GXColor sc = r->pass_perfect ? rgb(255, 226, 140) : rgb(215, 236, 255);
        direct_begin(&s_tex_shock, BLEND_ADD);
        oquad(k->pos, v3_scale(k->a, sz), v3_scale(k->b, sz), with_alpha(sc, 0.75f * cam * (1.0f - p) * (1.0f - p)), 0, 0, 1, 1);
        direct_end();
    }
    for (int q = 0; q < n; q++) {
        int i = order[q];
        const RingLook* L = &look[i];
        const GlRing* k = &gC.ring[i];
        if (k->kind == RK_BOOST && dist[i] < 200.0f) {
            direct_begin(&s_tex_chev, BLEND_ADD);
            float scroll = fmodf(g.t * 1.5f, 1.0f);
            GXColor cc = with_alpha(CYAN, (L->next ? 0.75f : 0.4f) * L->alpha);
            oquad(k->pos, v3_scale(k->a, k->radius * 0.55f), v3_scale(k->b, k->radius * 0.55f), cc, 0, scroll, 1, scroll + 1);
            direct_end();
        }
        if (!L->next) continue;
        // the next hoop: a faint veil across its opening and a beacon when it is far away
        direct_begin(&g_tex_dot, BLEND_ADD);
        oquad(k->pos, v3_scale(k->a, k->radius * 1.08f), v3_scale(k->b, k->radius * 1.08f), with_alpha(L->glow, 0.1f), 0, 0, 1, 1);
        if (dist[i] > 60.0f) {
            V3 side = v3_norm(v3_cross(v3(0, 1, 0), v3_sub(s_eye, k->pos)));
            float bw = 0.5f + dist[i] * 0.006f;
            V3 c0 = v3_add(k->pos, v3(0, k->radius, 0)), c1 = v3_add(c0, v3(0, 40, 0));
            GXColor b0 = with_alpha(L->glow, 0.45f * saturate((dist[i] - 60.0f) / 40.0f)), b1 = with_alpha(L->glow, 0);
            gfx_count(2, 0);
            GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
            dv(v3_sub(c0, v3_scale(side, bw)), b0, 0.5f, 0.5f);
            dv(v3_add(c0, v3_scale(side, bw)), b0, 0.5f, 0.5f);
            dv(v3_add(c1, v3_scale(side, bw * 0.2f)), b1, 0.5f, 0.5f);
            dv(v3_sub(c1, v3_scale(side, bw * 0.2f)), b1, 0.5f, 0.5f);
            GX_End();
        }
        direct_end();
        if (dist[i] < 120.0f && g.nviews == 1) {
            bb_begin(&g_tex_star, BLEND_ADD, 6);
            for (int j = 0; j < 6; j++) {
                float a = g.t * 0.9f + j * TAU_F / 6;
                V3 p = v3_add(k->pos, v3_add(v3_scale(k->a, cosf(a) * k->radius), v3_scale(k->b, sinf(a) * k->radius)));
                bb(p, 0.42f + 0.12f * sinf(g.t * 7.0f + j), with_alpha(L->glow, 0.8f));
            }
            bb_end();
        }
    }
}

// ---------------------------------------------------------------- racers

static void draw_racers(const GlView* v) {
    for (int i = 0; i < g.n; i++) {
        GlRacer* r = &g.r[i];
        float d = v3_dist(s_eye, r->pos);
        if (d > (g.nviews > 2 ? 80.0f : 380.0f) || !visible(v3_sub(r->pos, v3(0, 0.5f, 0)), 3.0f)) continue;
        Mtx gm, pm;
        gl_glider_mtx(r, gm);
        // a rival the chase camera flies through fades out instead of filling the screen
        float fade = v->racer == i ? 1.0f : saturate((d - 3.0f) / 3.5f);
        if (fade <= 0.02f) continue;
        if (fade < 0.99f) { gfx_blend(BLEND_ALPHA); gfx_depth(true, false); }
        gfx_draw_tex(s_sail[i], gm, &s_tex_fabric, with_alpha(WHITE, fade), false);
        if (g.nviews > 2 ? v->racer == i : d < 120.0f) gfx_draw_soft(s_frame, gm, with_alpha(WHITE, fade));
        if (fade < 0.99f) { gfx_blend(BLEND_OFF); gfx_depth(true, true); }
        if (fade < 0.75f) continue;
        // the pilot is a few pixels tall at range in split screen; the sail carries the read
        // quadrants draw only their own pilot; rivals read by their sail colors
        float skip = g.nviews > 2 ? 0.0f : g.nviews == 2 ? 25.0f : 140.0f;
        if (d > skip && v->racer != i) continue;
        gl_peb_mtx(r, gm, pm);
        int lod = peb_lod_for(v3_sub(r->pos, v3(0, 1, 0)));
        if (v->racer == i && d < 16.0f) lod = 0;
        // a quadrant shows the pilot a few dozen pixels tall: medium detail reads the same
        if (g.nviews > 2) lod = lod < 1 ? 1 : lod;
        peb_draw_lod(&g.peb[i], &r->pose, pm, lod);
    }
}

static void draw_racer_fx(const GlView* v) {
    bool split = g.nviews > 2;
    direct_begin(&g_tex_white, BLEND_ALPHA);
    for (int i = 0; i < g.n; i++) {
        GlRacer* r = &g.r[i];
        float d = v3_dist(s_eye, r->pos);
        if (d > (split ? 45.0f : 100.0f) || (i != v->racer && d < 4.5f) || !visible(r->pos, 4.0f)) continue;
        if (split && i != v->racer) continue;
        GXColor sc = peb_favorite_color(&g.peb[i]);
        if (r->perfect_chain >= 3) sc = color_lerp(sc, GOLD, 0.5f + 0.5f * sinf(g.t * 6.0f));
        ribbon(r->scarf, GL_SCARF_N, 0.085f, 0.03f, sc, color_lerp(sc, WHITE, 0.3f));
        float flow = r->perfect_chain >= 3 ? 1.0f : 0.0f;
        float vis = saturate((r->speed - 23.0f) / 9.0f) * 0.55f + r->boost_vis * 0.5f + r->draft * 0.35f + flow * 0.4f;
        if (vis > 0.02f && r->trail_count > 2 && (!split || i == v->racer)) {
            GXColor tc = flow > 0 ? GOLD : WHITE;
            for (int s = 0; s < 2; s++) {
                V3 pts[GL_TRAIL_N];
                int n = r->trail_count;
                for (int k = 0; k < n; k++) pts[k] = r->trail[s][(r->trail_head - 1 - k + GL_TRAIL_N * 2) % GL_TRAIL_N];
                ribbon(pts, n, 0.045f, 0.005f, with_alpha(tc, minf(vis, 1.0f) * 0.6f), with_alpha(tc, 0));
            }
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

static void draw_stars(void) {
    if (g.nviews > 2) return;   // quadrants: stars stay on the shared map only
    int live = 0;
    for (int s = 0; s < gC.nstar; s++) {
        GlStar* st = &gC.star[s];
        if (st->respawn > 0 || v3_dist(s_eye, st->pos) > 200.0f || !visible(st->pos, 4.0f)) continue;
        live++;
        float bob = sinf(g.t * 2.0f + st->phase) * 0.25f;
        Mtx m;
        mtx_trs(m, v3_add(st->pos, v3(0, bob, 0)), g.t * 2.0f + st->phase, v3(1.1f, 1.1f, 1.1f));
        gfx_draw_soft(s_star, m, WHITE);
    }
    if (!live || g.nviews > 1) return;
    bb_begin(NULL, BLEND_ADD, live);
    for (int s = 0; s < gC.nstar; s++) {
        GlStar* st = &gC.star[s];
        if (st->respawn > 0 || v3_dist(s_eye, st->pos) > 200.0f || !visible(st->pos, 4.0f)) continue;
        float pulse = 0.5f + 0.5f * sinf(g.t * 4.0f + st->phase);
        bb(st->pos, 3.4f + 0.6f * pulse, rgba(255, 214, 110, (u8)(50 + 40 * pulse)));
    }
    bb_end();
}

static void draw_updrafts(void) {
    bool split = g.nviews > 2;
    if (split) return;   // quadrants: the course climbs without needing to see the thermal
    for (int u = 0; u < gC.nup; u++) {
        const GlUpdraft* up = &gC.up[u];
        if (v3_dist_xz(s_eye, up->base) > 260.0f) continue;
        float H = up->top - up->base.y;
        // fade out as the camera flies into the thermal so it never smears across the view
        float near = smoothstep(up->radius * 0.8f, up->radius * 2.6f, v3_dist_xz(s_eye, up->base));
        if (near < 0.02f) continue;
        gfx_cull(GX_CULL_NONE);
        if (split) { gfx_depth(true, true); gfx_blend(BLEND_OFF); gfx_cull(GX_CULL_BACK); continue; }
        // thin wisps spiralling up the thermal
        direct_begin(&g_tex_white, BLEND_ADD);
        int nh = 4;
        for (int h = 0; h < nh; h++) {
            V3 pts[14];
            float ph = fmodf(g.t * 0.35f + h * 0.27f, 1.0f);
            for (int k = 0; k < 14; k++) {
                float y = up->base.y + H * (0.1f + 0.85f * fmodf(ph + k * 0.022f, 1.0f));
                float a = g.t * 2.2f + h * TAU_F / nh + k * 0.32f;
                float rr = up->radius * (0.45f + 0.15f * sinf(h * 1.7f + k * 0.2f));
                pts[k] = v3(up->base.x + cosf(a) * rr, y, up->base.z + sinf(a) * rr);
            }
            ribbon(pts, 14, 0.04f, 0.01f, rgba(235, 248, 255, (u8)(55 * near)), rgba(235, 248, 255, 0));
        }
        direct_end();
        int motes = 28;
        bb_begin(NULL, BLEND_ADD, motes);
        for (int j = 0; j < motes; j++) {
            float ph = j * 0.618f;
            float y = fmodf(g.t * 6.0f + ph * H * 1.7f, H);
            float a = g.t * 2.3f + j * 1.3f;
            float rr = up->radius * (0.2f + 0.6f * fmodf(ph * 7.3f, 1.0f));
            float fade = smoothstep(0, 2.0f, y) * (1.0f - smoothstep(H - 4.0f, H, y));
            float tw = 0.6f + 0.4f * sinf(g.t * 9.0f + j * 2.3f);
            bb(v3(up->base.x + cosf(a) * rr, up->base.y + y, up->base.z + sinf(a) * rr), 0.32f, rgba(235, 248, 255, (u8)(150 * fade * tw * (0.4f + 0.6f * near))));
        }
        bb_end();
        gfx_cull(GX_CULL_BACK);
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
    draw_racers(v);
    draw_stars();
    draw_rings(v);
    world_draw_sea(0);
    draw_shadows();
    draw_updrafts();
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
