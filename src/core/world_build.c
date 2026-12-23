// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// landmark geometry: resort villas around the plaza, the lighthouse, the pier and boats.
// everything appends to the current mb builder in world space.
#include "world_internal.h"

static float h01(u32 h) { return (h & 0xffff) / 65535.0f; }

int g_wb_lod;

// ---------------------------------------------------------------- primitives

void wb_box(V3 c, V3 size, float yaw, GXColor col) {
    Mtx m;
    mtx_trs(m, c, yaw, size);
    mb_box(m, col);
}

void wb_box_xf(Mtx parent, V3 c, V3 size, float yaw, GXColor col) {
    Mtx l, m;
    mtx_trs(l, c, yaw, size);
    mtx_mul(m, parent, l);
    mb_box(m, col);
}

static void basis_from(V3 a, V3 b, V3* x, V3* y, V3* z, float* len) {
    V3 ax = v3_sub(b, a);
    *len = v3_len(ax);
    *y = v3_scale(ax, 1.0f / maxf(*len, 1e-5f));
    V3 ref = fabsf(y->y) < 0.9f ? v3(0, 1, 0) : v3(1, 0, 0);
    *x = v3_norm(v3_cross(ref, *y));
    *z = v3_cross(*x, *y);
}

void wb_beam(V3 a, V3 b, float w, float d, GXColor col) {
    V3 x, y, z;
    float len;
    basis_from(a, b, &x, &y, &z, &len);
    if (len < 1e-4f) return;
    V3 c = v3_lerp(a, b, 0.5f);
    Mtx m = {{x.x * w, y.x * len, z.x * d, c.x}, {x.y * w, y.y * len, z.y * d, c.y}, {x.z * w, y.z * len, z.z * d, c.z}};
    mb_box(m, col);
}

#define BAR_UNDER 1                    // sides are always there; the rest only where it can be seen
#define BAR_TOP 2
// a w x h bar bent along a row of points; it has no ends
static void bar(const V3* p, int n, float w, float h, GXColor top, GXColor col, int faces) {
    V3 q0[4], q1[4];
    for (int k = 0; k < n; k++) {
        V3 t = v3_norm(v3_sub(p[k + 1 < n ? k + 1 : k], p[k ? k - 1 : 0])), s = v3_norm(v3(t.z, 0, -t.x)), u = v3_cross(t, s);
        for (int c = 0; c < 4; c++) q1[c] = v3_add(p[k], v3_add(v3_scale(s, (c == 1 || c == 2 ? 0.5f : -0.5f) * w), v3_scale(u, (c < 2 ? 0.5f : -0.5f) * h)));
        if (k) {
            if (faces & BAR_TOP) wb_flat_quad(q0[0], q1[0], q1[1], q0[1], top);
            wb_flat_quad(q0[1], q1[1], q1[2], q0[2], col);
            if (faces & BAR_UNDER) wb_flat_quad(q0[2], q1[2], q1[3], q0[3], color_scale(col, 0.7f));
            wb_flat_quad(q0[3], q1[3], q1[0], q0[0], col);
        }
        memcpy(q0, q1, sizeof q0);
    }
}

// an upward-facing rectangle at height y
void wb_top_quad(float x0, float z0, float x1, float z1, float y, GXColor c) {
    u16 a = mb_count();
    mb_vert(v3(x0, y, z0), v3(0, 1, 0), c);
    mb_vert(v3(x0, y, z1), v3(0, 1, 0), c);
    mb_vert(v3(x1, y, z1), v3(0, 1, 0), c);
    mb_vert(v3(x1, y, z0), v3(0, 1, 0), c);
    mb_quad(a, a + 1, a + 2, a + 3);
}

// one flat quad on a box face in xf space; n is the face's local outward axis
static void face_quad(Mtx xf, V3 c, V3 n, float w, float h, GXColor col) {
    V3 r = v3_scale(v3_cross(v3(0, 1, 0), n), w * 0.5f), u = v3(0, h * 0.5f, 0);
    V3 nw = v3_norm(mtx_apply_dir(xf, n));
    u16 a = mb_count();
    mb_vert(mtx_apply(xf, v3_sub(v3_sub(c, r), u)), nw, col);
    mb_vert(mtx_apply(xf, v3_sub(v3_add(c, r), u)), nw, col);
    mb_vert(mtx_apply(xf, v3_add(v3_add(c, r), u)), nw, col);
    mb_vert(mtx_apply(xf, v3_add(v3_sub(c, r), u)), nw, col);
    mb_quad(a, a + 1, a + 2, a + 3);
}

void wb_pole(V3 a, V3 b, float r0, float r1, int seg, GXColor c0, GXColor c1, bool cap) {
    V3 x, y, z;
    float len;
    basis_from(a, b, &x, &y, &z, &len);
    if (len < 1e-4f) return;
    Mtx m = {{x.x, y.x * len, z.x, a.x}, {x.y, y.y * len, z.y, a.y}, {x.z, y.z * len, z.z, a.z}};
    wb_frustum(m, r0, r1, seg, c0, c1, cap);
}

static void quad_bands(V3 b0, V3 b1, V3 t1, V3 t0, int bands, GXColor c, GXColor c2) {
    for (int k = 0; k < bands; k++) {
        float u0 = (float)k / bands, u1 = (float)(k + 1) / bands;
        V3 p0 = v3_lerp(b0, t0, u0), p1 = v3_lerp(b1, t1, u0), p2 = v3_lerp(b1, t1, u1), p3 = v3_lerp(b0, t0, u1);
        GXColor col = (k & 1) ? c2 : c;
        if (v3_dist(p2, p3) < 1e-4f) wb_flat_tri(p0, p1, p2, col);
        else wb_flat_quad(p0, p1, p2, p3, col);
    }
}

// hip roof over a w x d footprint centered on the local origin (ridge along local x)
typedef struct { V3 b0, b1, t1, t0; GXColor c; } RoofQ;
#define MAX_ROOFQ 160
static RoofQ s_roofq[MAX_ROOFQ];
static int s_nroofq;

static void roof_face(V3 b0, V3 b1, V3 t1, V3 t0, GXColor c) {
    if (s_nroofq < MAX_ROOFQ) s_roofq[s_nroofq++] = (RoofQ){b0, b1, t1, t0, c};
}

// tile courses run along the eave; uv in world units so every roof tiles at the same scale
void wb_build_roofs(void) {
    for (int i = 0; i < s_nroofq; i++) {
        RoofQ* q = &s_roofq[i];
        V3 eu = v3_norm(v3_sub(q->b1, q->b0));
        V3 up = v3_sub(q->t0, q->b0);
        up = v3_norm(v3_sub(up, v3_scale(eu, v3_dot(up, eu))));
        V3 n = v3_norm(v3_cross(v3_sub(q->b1, q->b0), v3_sub(q->t1, q->b0)));
        V3 pts[4] = {q->b0, q->b1, q->t1, q->t0};
        u16 vi[4];
        for (int k = 0; k < 4; k++) {
            V3 d = v3_sub(pts[k], q->b0);
            vi[k] = mb_vert_uv(pts[k], n, q->c, v3_dot(d, eu) / 3.6f + 0.01f, v3_dot(d, up) / 1.8f + 0.01f);
        }
        mb_tri(vi[0], vi[1], vi[2]);
        if (v3_dist(q->t1, q->t0) > 1e-3f) mb_tri(vi[0], vi[2], vi[3]);
    }
    s_nroofq = 0;
}

static void hip_roof(Mtx xf, float W, float D, float y0, float rise, float over, GXColor c) {
    float w = W * 0.5f + over, d = D * 0.5f + over, rl = maxf(w - d, 0.05f);
    V3 e0 = mtx_apply(xf, v3(-w, y0, d)), e1 = mtx_apply(xf, v3(w, y0, d)), e2 = mtx_apply(xf, v3(w, y0, -d)), e3 = mtx_apply(xf, v3(-w, y0, -d));
    V3 r0 = mtx_apply(xf, v3(-rl, y0 + rise, 0)), r1 = mtx_apply(xf, v3(rl, y0 + rise, 0));
    GXColor c2 = color_scale(c, 0.92f);
    if (g_wb_lod) {
        quad_bands(e0, e1, r1, r0, 1, c, c2);
        quad_bands(e2, e3, r0, r1, 1, c, c2);
        quad_bands(e1, e2, r1, r1, 1, c, c2);
        quad_bands(e3, e0, r0, r0, 1, c, c2);
    } else {
        roof_face(e0, e1, r1, r0, c);
        roof_face(e2, e3, r0, r1, c);
        roof_face(e1, e2, r1, r1, c);
        roof_face(e3, e0, r0, r0, c);
    }
    // white fascia band under the eaves
    wb_box_xf(xf, v3(0, y0 - 0.07f, 0), v3(2 * w, 0.16f, 2 * d), 0, rgb(238, 234, 226));
    if (g_wb_lod < 2) wb_box_xf(xf, v3(0, y0 + rise + 0.02f, 0), v3(2 * rl + 0.1f, 0.1f, 0.18f), 0, color_scale(c, 0.85f));
}

// ---------------------------------------------------------------- town

static const GXColor STUCCO[6] = {{240, 236, 226, 255}, {236, 224, 204, 255}, {232, 214, 196, 255}, {226, 230, 222, 255},
                                  {238, 224, 178, 255}, {232, 208, 196, 255}};
static const GXColor ROOFS[3] = {{186, 104, 76, 255}, {156, 88, 66, 255}, {112, 120, 134, 255}};
static const GXColor CANVAS[3] = {{58, 96, 140, 255}, {176, 72, 60, 255}, {64, 120, 96, 255}};
static const GXColor TERRACOTTA = {186, 104, 76, 255};
static const GXColor SHUTTER[3] = {{92, 138, 148, 255}, {112, 140, 104, 255}, {84, 110, 150, 255}};
static const GXColor STONE_B = {176, 168, 156, 255}, WOOD_D = {128, 92, 66, 255};

// a masonry plinth under a building on a slope: warm coursed stone, a lighter cap ledge and a
// darker damp foot, instead of one grey block. top is the floor height in xf space (0)
static void plinth(Mtx xf, float zoff, float W, float D, float foot) {
    if (foot <= 0.05f) return;
    static const GXColor C[3] = {{188, 176, 156, 255}, {176, 164, 146, 255}, {182, 170, 150, 255}};
    int courses = foot > 1.4f ? 3 : foot > 0.6f ? 2 : 1;
    float y = 0.06f, ch = (foot + 0.06f) / courses;
    for (int k = 0; k < courses; k++) {
        float y1 = y - ch;
        GXColor c = k == courses - 1 ? color_scale(C[k % 3], 0.84f) : C[k % 3];
        wb_box_xf(xf, v3(0, (y + y1) * 0.5f, zoff), v3(W + 0.3f + 0.04f * k, ch + 0.01f, D + 0.3f + 0.04f * k), 0, c);
        y = y1;
    }
    wb_box_xf(xf, v3(0, 0.08f, zoff), v3(W + 0.42f, 0.1f, D + 0.42f), 0, rgb(206, 196, 180));
}

static float ground_max(float x, float z, float r) {
    float h = world_island_height(x, z);
    for (int i = 0; i < 8; i++) {
        float a = TAU_F * i / 8;
        h = maxf(h, world_island_height(x + sinf(a) * r, z + cosf(a) * r));
    }
    return h;
}

static float ground_min(float x, float z, float r) {
    float h = world_island_height(x, z);
    for (int i = 0; i < 8; i++) {
        float a = TAU_F * i / 8;
        h = minf(h, world_island_height(x + sinf(a) * r, z + cosf(a) * r));
    }
    return h;
}

// window on a wall facing local +z at c (center); glass is emissive
static void window(Mtx xf, V3 c, float w, float h, GXColor shutter, bool shutters) {
    GXColor frame = rgb(244, 242, 236);
    if (g_wb_lod) {
        wb_box_xf(xf, v3(c.x, c.y, c.z + 0.02f), v3(w + 0.1f, h + 0.1f, 0.06f), 0, rgb(70, 86, 102));
        if (shutters)
            for (int s = -1; s <= 1; s += 2) wb_box_xf(xf, v3(c.x + s * (w * 0.5f + 0.32f), c.y, c.z + 0.03f), v3(0.44f, h + 0.06f, 0.06f), 0, shutter);
        return;
    }
    // one frame slab behind the glass, a sill and a mullion
    wb_box_xf(xf, v3(c.x, c.y, c.z + 0.01f), v3(w + 0.16f, h + 0.16f, 0.06f), 0, frame);
    wb_box_xf(xf, v3(c.x, c.y - h * 0.5f - 0.08f, c.z + 0.07f), v3(w + 0.26f, 0.08f, 0.16f), 0, frame);
    wb_box_xf(xf, v3(c.x, c.y, c.z + 0.075f), v3(0.05f, h, 0.05f), 0, frame);
    wb_box_xf(xf, v3(c.x, c.y + h * 0.12f, c.z + 0.07f), v3(w, 0.04f, 0.04f), 0, frame);
    if (shutters)
        for (int s = -1; s <= 1; s += 2) wb_box_xf(xf, v3(c.x + s * (w * 0.5f + 0.32f), c.y, c.z + 0.04f), v3(0.44f, h + 0.06f, 0.06f), 0, shutter);
    V3 g = mtx_apply(xf, v3(c.x, c.y, c.z + 0.06f));
    wp_add_glass(g, v3(w, h, 0.02f), atan2f(xf[0][2], xf[2][2]));
}

static void door(Mtx xf, V3 c, GXColor col) {
    if (g_wb_lod) {
        wb_box_xf(xf, v3(c.x, c.y + 0.72f, c.z + 0.02f), v3(0.82f, 1.46f, 0.1f), 0, col);
        return;
    }
    Mtx l, m;
    mtx_trs(l, v3(c.x, c.y + 0.72f, c.z + 0.02f), 0, v3(1, 1, 1));
    mtx_mul(m, xf, l);
    mb_rounded_box(m, v3(0.82f, 1.46f, 0.1f), 0.05f, 1, col);
    wb_box_xf(xf, v3(c.x, c.y + 1.5f, c.z + 0.04f), v3(1.0f, 0.1f, 0.12f), 0, rgb(244, 242, 236));
    wb_box_xf(xf, v3(c.x + 0.26f, c.y + 0.75f, c.z + 0.09f), v3(0.06f, 0.06f, 0.05f), 0, rgb(200, 170, 90));
}

// one or two storey stucco villa; local +z faces the plaza
static void villa(V3 p, float yaw, float W, float D, int floors, int style) {
    // the floor sits part way up the slope: the uphill side goes into the hill, so the stone
    // plinth on the downhill side stays a plinth rather than a tower
    float hi = ground_max(p.x, p.z, maxf(W, D) * 0.55f), low = ground_min(p.x, p.z, maxf(W, D) * 0.62f);
    float fy = lerpf(low, hi, 0.55f) + 0.12f;
    Mtx xf;
    mtx_trs(xf, v3(p.x, fy, p.z), yaw, v3(1, 1, 1));
    GXColor wall = STUCCO[style % 6], sh = SHUTTER[style % 3];
    float fh = 2.45f, H = fh * floors;
    float foot = fy - low + 0.4f;
    if (g_wb_lod >= 2) {
        // very far: the massing, flat window panes with shutters, door and roof
        GXColor glass = rgb(66, 80, 94);
        plinth(xf, 0, W, D, foot);
        wb_box_xf(xf, v3(0, H * 0.5f + 0.06f, 0), v3(W, H, D), 0, wall);
        for (int f = 0; f < floors; f++) {
            float y = f * fh + 1.35f, z = D * 0.5f + 0.02f;
            int nw = f == 0 ? 2 : 3;
            for (int k = 0; k < nw; k++) {
                float x = nw == 2 ? (k ? 0.3f : -0.3f) * W : (k - 1) * W * 0.3f;
                face_quad(xf, v3(x, y, z), v3(0, 0, 1), 0.62f, 0.78f, glass);
                if (nw == 2 || k != 1)
                    for (int s = -1; s <= 1; s += 2) face_quad(xf, v3(x + s * 0.63f, y, z), v3(0, 0, 1), 0.44f, 0.84f, sh);
            }
            if (f > 0) wb_box_xf(xf, v3(0, f * fh + 0.12f, D * 0.5f + 0.45f), v3(W * 0.62f, 0.12f, 0.9f), 0, rgb(236, 232, 224));
            face_quad(xf, v3(W * 0.5f + 0.02f, y, 0), v3(1, 0, 0), 0.56f, 0.72f, glass);
            face_quad(xf, v3(-W * 0.5f - 0.02f, y, 0), v3(-1, 0, 0), 0.56f, 0.72f, glass);
        }
        face_quad(xf, v3(0, 0.85f, D * 0.5f + 0.02f), v3(0, 0, 1), 0.82f, 1.46f, style & 1 ? rgb(70, 104, 120) : WOOD_D);
        hip_roof(xf, W, D, H + 0.08f, minf(W, D) * 0.36f, 0.38f, wb_vary(ROOFS[(style / 2) % 3], (u32)style * 77, 0.05f));
        return;
    }
    plinth(xf, 0, W, D, foot);
    wb_box_xf(xf, v3(0, H * 0.5f + 0.06f, 0), v3(W, H, D), 0, wall);
    wb_box_xf(xf, v3(0, 0.2f, 0), v3(W + 0.06f, 0.28f, D + 0.06f), 0, color_scale(wall, 0.86f));
    // a door high above the slope gets a landing and a solid flight along the wall, down to the grass
    float drop = fy - world_island_height(p.x + sinf(yaw) * (D * 0.5f + 0.9f), p.z + cosf(yaw) * (D * 0.5f + 0.9f));
    for (int k = 0; drop > 0.4f && k < 24; k++) {
        float lx = k ? -0.8f - (k - 0.5f) * 0.28f : 0, top = 0.1f - k * 0.2f, lz = D * 0.5f + 0.55f;
        V3 at = mtx_apply(xf, v3(lx, 0, lz));
        float h = fy + top - world_island_height(at.x, at.z) + 0.4f;
        if (h < 0.45f) break;
        wb_box_xf(xf, v3(lx, top - h * 0.5f, lz), v3(k ? 0.28f : 1.6f, h, 1.1f), 0, k & 1 ? STONE_B : color_scale(STONE_B, 0.94f));
    }
    for (int f = 0; f < floors; f++) {
        float y = f * fh + 1.35f;
        if (f == 0) {
            door(xf, v3(0, 0.12f, D * 0.5f), style & 1 ? rgb(70, 104, 120) : WOOD_D);
            window(xf, v3(-W * 0.3f, y, D * 0.5f), 0.62f, 0.78f, sh, true);
            window(xf, v3(W * 0.3f, y, D * 0.5f), 0.62f, 0.78f, sh, true);
        } else {
            for (int k = -1; k <= 1; k++) window(xf, v3(k * W * 0.3f, y, D * 0.5f), 0.56f, 0.8f, sh, k != 0);
            // balcony
            wb_box_xf(xf, v3(0, f * fh + 0.12f, D * 0.5f + 0.45f), v3(W * 0.62f, 0.12f, 0.9f), 0, rgb(236, 232, 224));
            for (int k = 0; k <= 8 && !g_wb_lod; k++)
                wb_box_xf(xf, v3(-W * 0.3f + k * W * 0.6f / 8, f * fh + 0.5f, D * 0.5f + 0.85f), v3(0.05f, 0.62f, 0.05f), 0, rgb(60, 66, 72));
            wb_box_xf(xf, v3(0, f * fh + 0.83f, D * 0.5f + 0.85f), v3(W * 0.62f, 0.06f, 0.07f), 0, rgb(60, 66, 72));
        }
        // side windows
        Mtx side, sm;
        mtx_trs(side, v3(W * 0.5f, 0, 0), PI_F * 0.5f, v3(1, 1, 1));
        mtx_mul(sm, xf, side);
        window(sm, v3(0, y, 0), 0.56f, 0.72f, sh, true);
        mtx_trs(side, v3(-W * 0.5f, 0, 0), -PI_F * 0.5f, v3(1, 1, 1));
        mtx_mul(sm, xf, side);
        window(sm, v3(0, y, 0), 0.56f, 0.72f, sh, true);
    }
    float rise = minf(W, D) * 0.36f;
    hip_roof(xf, W, D, H + 0.08f, rise, 0.38f, wb_vary(ROOFS[(style / 2) % 3], (u32)style * 77, 0.05f));
    wo_house(mtx_apply(xf, v3(0, H + 0.08f, 0)), W + 0.5f, D + 0.5f, yaw, rise);
    if (floors == 2) wo_house(mtx_apply(xf, v3(0, fh + 0.86f, D * 0.5f + 0.45f)), W * 0.62f, 0.9f, yaw, 0);
    // chimney through the back slope
    if (floors == 2 || style % 3 == 2) {
        wb_box_xf(xf, v3(W * 0.26f, H + rise * 0.55f + 0.3f, -D * 0.18f), v3(0.55f, rise + 0.9f, 0.55f), 0, color_scale(wall, 0.92f));
        wb_box_xf(xf, v3(W * 0.26f, H + rise * 1.05f + 0.78f, -D * 0.18f), v3(0.72f, 0.12f, 0.72f), 0, rgb(96, 92, 90));
        wo_house(mtx_apply(xf, v3(W * 0.26f, H + rise * 1.05f + 0.84f, -D * 0.18f)), 0.72f, 0.72f, yaw, 0);
    }
    if (!g_wb_lod) {
        // striped canvas awning over the door
        if (style % 2 == 0) {
            GXColor cv = CANVAS[style % 3];
            for (int i = 0; i < 5; i++) {
                Mtx l, m;
                mtx_trs_euler(l, v3(-0.75f + i * 0.375f, 2.05f, D * 0.5f + 0.42f), v3(0.5f, 0, 0), v3(0.38f, 0.04f, 0.9f));
                mtx_mul(m, xf, l);
                mb_box(m, (i & 1) ? rgb(240, 238, 232) : cv);
            }
        }
        // window boxes of flowers under the ground floor windows
        if (style % 2 == 1)
            for (int s = -1; s <= 1; s += 2) {
                wb_box_xf(xf, v3(s * W * 0.3f, 0.78f, D * 0.5f + 0.16f), v3(0.8f, 0.2f, 0.24f), 0, rgb(150, 104, 72));
                for (int k = 0; k < 4; k++) {
                    Mtx l, m;
                    mtx_trs(l, v3(s * W * 0.3f - 0.3f + k * 0.2f, 0.94f, D * 0.5f + 0.18f), 0, v3(0.08f, 0.08f, 0.08f));
                    mtx_mul(m, xf, l);
                    mb_sphere(m, 4, 3, (k & 1) ? rgb(220, 70, 90) : rgb(244, 200, 70));
                }
            }
        // hanging sign on a bracket by the door
        if (style == 1 || style == 4) {
            wb_box_xf(xf, v3(1.25f, 2.0f, D * 0.5f + 0.35f), v3(0.06f, 0.06f, 0.7f), 0, rgb(50, 54, 60));
            wb_box_xf(xf, v3(1.25f, 1.72f, D * 0.5f + 0.55f), v3(0.06f, 0.46f, 0.6f), 0, CANVAS[(style + 1) % 3]);
            wb_box_xf(xf, v3(1.28f, 1.72f, D * 0.5f + 0.55f), v3(0.02f, 0.3f, 0.42f), 0, rgb(240, 236, 226));
        }
    }
    // stone step and a pair of potted shrubs by the door
    wb_box_xf(xf, v3(0, 0.0f, D * 0.5f + 0.42f), v3(1.3f, 0.24f, 0.62f), 0, STONE_B);
    for (int s = -1; s <= 1 && !g_wb_lod; s += 2) {
        Mtx l, m;
        mtx_trs(l, v3(s * 0.95f, 0.0f, D * 0.5f + 0.45f), 0, v3(0.26f, 0.42f, 0.26f));
        mtx_mul(m, xf, l);
        wb_frustum(m, 0.8f, 1.0f, 8, rgb(170, 100, 76), rgb(186, 112, 84), true);
        mtx_trs(l, v3(s * 0.95f, 0.62f, D * 0.5f + 0.45f), 0, v3(0.34f, 0.32f, 0.34f));
        mtx_mul(m, xf, l);
        mb_sphere(m, 7, 5, rgb(78, 128, 66));
    }
    (void)foot;
}

static void cafe(V3 p, float yaw) {
    float low = ground_min(p.x, p.z, 3.4f), fy = low + 0.12f;
    Mtx xf;
    mtx_trs(xf, v3(p.x, fy, p.z), yaw, v3(1, 1, 1));
    float W = 5.2f, D = 3.4f, H = 2.6f;
    float foot = fy - low + 0.4f;
    if (g_wb_lod >= 2) {
        plinth(xf, 0.3f, W + 0.1f, D + 0.7f, foot);
        wb_box_xf(xf, v3(0, H * 0.5f + 0.06f, -0.2f), v3(W, H, D), 0, STUCCO[1]);
        face_quad(xf, v3(-0.7f, 1.62f, D * 0.5f - 0.18f), v3(0, 0, 1), 2.4f, 1.0f, rgb(66, 80, 94));
        face_quad(xf, v3(1.7f, 0.85f, D * 0.5f - 0.18f), v3(0, 0, 1), 0.82f, 1.46f, WOOD_D);
        wb_box_xf(xf, v3(0, H - 0.25f, D * 0.5f + 0.4f), v3(W - 0.3f, 0.06f, 1.2f), 0, rgb(58, 96, 140));
        hip_roof(xf, W, D, H + 0.08f, 1.1f, 0.35f, TERRACOTTA);
        return;
    }
    plinth(xf, 0.3f, W + 0.1f, D + 0.7f, foot);
    wb_box_xf(xf, v3(0, H * 0.5f + 0.06f, -0.2f), v3(W, H, D), 0, STUCCO[1]);
    wb_box_xf(xf, v3(0, 0.2f, -0.2f), v3(W + 0.06f, 0.28f, D + 0.06f), 0, color_scale(STUCCO[1], 0.86f));
    // wide serving window with a counter, and a door
    wb_box_xf(xf, v3(-0.7f, 1.0f, D * 0.5f - 0.05f), v3(2.6f, 0.12f, 0.5f), 0, rgb(150, 110, 78));
    V3 g = mtx_apply(xf, v3(-0.7f, 1.62f, D * 0.5f - 0.18f));
    if (g_wb_lod) wb_box(g, v3(2.4f, 1.0f, 0.08f), yaw, rgb(70, 86, 102));
    else wp_add_glass(g, v3(2.4f, 1.0f, 0.04f), yaw);
    door(xf, v3(1.7f, 0.12f, D * 0.5f - 0.2f), WOOD_D);
    hip_roof(xf, W, D, H + 0.08f, 1.1f, 0.35f, TERRACOTTA);
    wo_house(mtx_apply(xf, v3(0, H + 0.08f, -0.1f)), W + 0.5f, D + 0.5f, yaw, 1.1f);
    wo_house(mtx_apply(xf, v3(0, H - 0.2f, D * 0.5f + 0.4f)), W - 0.3f, 1.2f, yaw, 0);
    // striped awning sloping over the counter
    for (int i = 0; i < 9; i++) {
        Mtx l, m;
        if (g_wb_lod && (i & 1)) continue;
        float x = -W * 0.5f + 0.15f + i * (W - 0.3f) / 9 + (W - 0.3f) / 18;
        mtx_trs_euler(l, v3(x, H - 0.25f, D * 0.5f + 0.4f), v3(0.42f, 0, 0), v3((W - 0.3f) / 9 + 0.01f, 0.05f, 1.35f));
        mtx_mul(m, xf, l);
        mb_box(m, (i & 1) ? rgb(240, 238, 232) : rgb(58, 96, 140));
    }
    // sign board
    wb_box_xf(xf, v3(0, H + 0.6f, D * 0.5f + 0.15f), v3(2.0f, 0.5f, 0.1f), 0, rgb(58, 96, 140));
    wb_box_xf(xf, v3(0, H + 0.6f, D * 0.5f + 0.21f), v3(1.6f, 0.12f, 0.02f), 0, rgb(240, 238, 232));
}

// level with the shoppers in front: the back goes into the hill
static float stall_floor(float x, float z, float yaw) { return world_island_height(x + sinf(yaw) * 1.4f, z + cosf(yaw) * 1.4f) + 0.25f; }

static void market_stall(V3 p, float yaw) {
    float y = stall_floor(p.x, p.z, yaw), low = ground_min(p.x, p.z, 1.9f);
    Mtx xf;
    mtx_trs(xf, v3(p.x, y, p.z), yaw, v3(1, 1, 1));
    if (g_wb_lod >= 2) {
        wb_box_xf(xf, v3(0, -(y - low) * 0.5f + 0.02f, 0), v3(3.3f, y - low + 0.25f, 2.3f), 0, rgb(176, 168, 156));
        for (int sx = -1; sx <= 1; sx += 2) wb_box_xf(xf, v3(sx * 1.35f, 1.3f, 0), v3(0.11f, 2.6f, 1.8f), 0, rgb(168, 126, 88));
        wb_box_xf(xf, v3(0, 0.5f, 0.7f), v3(2.9f, 0.95f, 0.5f), 0, rgb(196, 156, 110));
        Mtx l, m;
        mtx_trs_euler(l, v3(0, 2.6f, 0), v3(-0.24f, 0, 0), v3(3.5f, 0.05f, 2.3f));
        mtx_mul(m, xf, l);
        mb_box(m, rgb(196, 92, 72));
        return;
    }
    GXColor wood = rgb(168, 126, 88);
    wo_house(mtx_apply(xf, v3(0, 2.75f, 0)), 3.5f, 2.3f, yaw, 0);
    // a stone pad levels the stall on the slope; posts stand on it
    wb_box_xf(xf, v3(0, -(y - low) * 0.5f + 0.02f, 0), v3(3.3f, y - low + 0.25f, 2.3f), 0, rgb(176, 168, 156));
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sz = -1; sz <= 1; sz += 2) {
            float hgt = sz < 0 ? 2.75f : 2.35f;
            wb_box_xf(xf, v3(sx * 1.35f, hgt * 0.5f, sz * 0.85f), v3(0.11f, hgt, 0.11f), 0, wood);
        }
    wb_box_xf(xf, v3(0, 0.5f, 0.7f), v3(2.9f, 0.95f, 0.5f), 0, rgb(196, 156, 110));
    wb_box_xf(xf, v3(0, 1.0f, 0.7f), v3(3.0f, 0.07f, 0.62f), 0, wood);
    for (int i = 0; i < 7; i++) {
        Mtx l, m;
        mtx_trs_euler(l, v3(-1.5f + 0.5f * i, 2.6f, 0), v3(-0.24f, 0, 0), v3(0.5f, 0.05f, 2.3f));
        mtx_mul(m, xf, l);
        mb_box(m, (i & 1) ? rgb(240, 236, 228) : rgb(196, 92, 72));
    }
    static const GXColor F[3] = {{232, 184, 60, 255}, {222, 118, 66, 255}, {128, 170, 74, 255}};
    for (int i = 0; i < 9 && !g_wb_lod; i++) {
        Mtx l, m;
        mtx_trs(l, v3(-1.15f + 0.29f * i, 1.12f, 0.64f + 0.12f * (i % 2)), 0, v3(0.12f, 0.11f, 0.12f));
        mtx_mul(m, xf, l);
        mb_sphere(m, 6, 4, F[(i / 3) % 3]);
    }
}

static const struct { float a, r; int kind; float w, d; int floors, style; } B[] = {
        {0.72f, 20.4f, 0, 4.6f, 3.6f, 1, 0}, {-0.85f, 20.4f, 0, 5.0f, 3.6f, 1, 2},
        {-2.05f, 20.6f, 0, 4.4f, 3.8f, 2, 3}, {1.85f, 20.8f, 1, 0, 0, 0, 0}, {2.62f, 17.1f, 2, 0, 0, 0, 0},
        {3.2f, 21.6f, 0, 4.2f, 3.6f, 2, 4},
};

// a beach kiosk by the road down to the sand and a boathouse on the marina quay
static void kiosk(V3 p, float yaw) {
    float y = ground_max(p.x, p.z, 1.8f) + 0.1f, low = ground_min(p.x, p.z, 2.0f);
    Mtx xf;
    mtx_trs(xf, v3(p.x, y, p.z), yaw, v3(1, 1, 1));
    if (g_wb_lod >= 2) {
        wb_box_xf(xf, v3(0, -(y - low) * 0.5f, 0), v3(3.2f, y - low + 0.3f, 2.6f), 0, rgb(176, 168, 156));
        wb_box_xf(xf, v3(0, 1.2f, 0), v3(3.0f, 2.4f, 2.4f), 0, STUCCO[4]);
        face_quad(xf, v3(0, 1.6f, 1.22f), v3(0, 0, 1), 2.0f, 0.9f, rgb(66, 80, 94));
        hip_roof(xf, 3.0f, 2.4f, 2.48f, 0.9f, 0.25f, ROOFS[0]);
        return;
    }
    wb_box_xf(xf, v3(0, -(y - low) * 0.5f, 0), v3(3.2f, y - low + 0.3f, 2.6f), 0, rgb(176, 168, 156));
    wb_box_xf(xf, v3(0, 1.2f, 0), v3(3.0f, 2.4f, 2.4f), 0, STUCCO[4]);
    wb_box_xf(xf, v3(0, 1.0f, 1.25f), v3(2.2f, 0.1f, 0.4f), 0, rgb(150, 110, 78));
    V3 g = mtx_apply(xf, v3(0, 1.6f, 1.21f));
    if (g_wb_lod) wb_box(g, v3(2.0f, 0.9f, 0.06f), yaw, rgb(70, 86, 102));
    else wp_add_glass(g, v3(2.0f, 0.9f, 0.03f), yaw);
    for (int i = 0; i < 6; i++) {
        Mtx l, m;
        mtx_trs_euler(l, v3(-1.25f + i * 0.5f, 2.35f, 1.6f), v3(0.45f, 0, 0), v3(0.5f, 0.05f, 1.0f));
        mtx_mul(m, xf, l);
        mb_box(m, (i & 1) ? rgb(240, 238, 232) : CANVAS[1]);
    }
    hip_roof(xf, 3.0f, 2.4f, 2.48f, 0.9f, 0.25f, ROOFS[0]);
    wb_box_xf(xf, v3(0, 3.6f, 1.1f), v3(1.6f, 0.4f, 0.08f), 0, CANVAS[0]);
    wo_house(mtx_apply(xf, v3(0, 2.48f, 0)), 3.4f, 2.8f, yaw, 0.9f);
    wo_house(mtx_apply(xf, v3(0, 2.4f, 1.6f)), 3.0f, 1.0f, yaw, 0);
}

static void boathouse(V3 p, float yaw) {
    float y = ground_max(p.x, p.z, 2.4f) + 0.1f, low = ground_min(p.x, p.z, 2.6f);
    Mtx xf;
    mtx_trs(xf, v3(p.x, y, p.z), yaw, v3(1, 1, 1));
    if (g_wb_lod >= 2) {
        wb_box_xf(xf, v3(0, -(y - low) * 0.5f, 0), v3(4.6f, y - low + 0.3f, 4.0f), 0, rgb(176, 168, 156));
        wb_box_xf(xf, v3(0, 1.4f, 0), v3(4.4f, 2.7f, 3.8f), 0, rgb(150, 112, 80));
        face_quad(xf, v3(0, 1.25f, 1.92f), v3(0, 0, 1), 2.4f, 2.3f, rgb(70, 96, 110));
        hip_roof(xf, 4.4f, 3.8f, 2.8f, 1.2f, 0.35f, ROOFS[2]);
        return;
    }
    GXColor plank = rgb(150, 112, 80);
    wb_box_xf(xf, v3(0, -(y - low) * 0.5f, 0), v3(4.6f, y - low + 0.3f, 4.0f), 0, rgb(176, 168, 156));
    for (int i = 0; i < 9; i++) wb_box_xf(xf, v3(0, 0.15f + i * 0.3f, 0), v3(4.4f, 0.28f, 3.8f), 0, wb_vary(plank, wt_hash(i, 64), 0.06f));
    wb_box_xf(xf, v3(0, 1.25f, 1.92f), v3(2.4f, 2.3f, 0.1f), 0, rgb(70, 96, 110));
    wb_box_xf(xf, v3(0, 2.55f, 1.96f), v3(2.7f, 0.14f, 0.12f), 0, rgb(236, 232, 224));
    hip_roof(xf, 4.4f, 3.8f, 2.8f, 1.2f, 0.35f, ROOFS[2]);
    wb_box_xf(xf, v3(0, 3.0f, 2.25f), v3(2.0f, 0.42f, 0.08f), 0, CANVAS[0]);
    wo_house(mtx_apply(xf, v3(0, 2.8f, 0)), 4.8f, 4.2f, yaw, 1.2f);
}

int wb_town_count(void) { return ARRAY_LEN(B) + 2; }

void wb_build_town_one(int i) {
    V3 c = g_spot[SPOT_PLAZA];
    if (i < ARRAY_LEN(B)) {
        V3 p = v3(c.x + sinf(B[i].a) * B[i].r, 0, c.z + cosf(B[i].a) * B[i].r);
        float yaw = B[i].a + PI_F;
        if (B[i].kind == 0) villa(p, yaw, B[i].w, B[i].d, B[i].floors, B[i].style);
        else if (B[i].kind == 1) cafe(p, yaw);
        else market_stall(p, yaw);
    } else if (i == ARRAY_LEN(B)) {
        kiosk(v3(-16.0f, 0, 22.0f), atan2f(2.0f + 16.0f, 24.0f - 22.0f));
    } else {
        boathouse(v3(-17.5f, 0, 34.0f), -PI_F * 0.5f);
    }
}

int wb_town_casters(WCaster* o, int max, const u16* site) {
    V3 c = g_spot[SPOT_PLAZA];
    int n = 0;
    for (int i = 0; i < ARRAY_LEN(B) && n < max; i++) {
        float x = c.x + sinf(B[i].a) * B[i].r, z = c.z + cosf(B[i].a) * B[i].r, yaw = B[i].a + PI_F;
        float W, D, top, zoff = 0, y0;
        if (B[i].kind == 0) {
            W = B[i].w; D = B[i].d;
            float fy = ground_max(x, z, maxf(W, D) * 0.55f) + 0.12f;
            top = fy + 2.45f * B[i].floors + minf(W, D) * 0.36f * 0.6f;
            y0 = fy - 1;
        } else if (B[i].kind == 1) {
            W = 5.2f; D = 3.4f; zoff = -0.2f;
            float fy = ground_min(x, z, 3.4f) + 0.12f;
            top = fy + 2.6f + 0.6f;
            y0 = fy - 1;
        } else {
            // market stall: the striped canopy and the counter
            float y = stall_floor(x, z, yaw);
            o[n++] = (WCaster){v3(x, 0, z), 0, 0, y + 2.3f, y + 2.75f, 1.75f, 1.2f, yaw, 0.9f, WC_BOX, site[i]};
            if (n < max) o[n++] = (WCaster){v3(x + sinf(yaw) * 0.7f, 0, z + cosf(yaw) * 0.7f), 0, 0, y, y + 1.0f, 1.45f, 0.25f, yaw, 1.0f, WC_BOX, site[i]};
            continue;
        }
        float ox = sinf(yaw) * zoff, oz = cosf(yaw) * zoff;
        o[n++] = (WCaster){v3(x + ox, 0, z + oz), 0, 0, y0, top, W * 0.5f + 0.1f, D * 0.5f + 0.1f, yaw, 1.0f, WC_BOX, site[i]};
    }
    // kiosk and boathouse
    static const float EX[2][5] = {{-16.0f, 22.0f, 1.5f, 1.2f, 3.1f}, {-17.5f, 34.0f, 2.2f, 1.9f, 3.6f}};
    float yaws[2] = {atan2f(2.0f + 16.0f, 24.0f - 22.0f), -PI_F * 0.5f};
    for (int i = 0; i < 2 && n < max; i++) {
        float g = ground_max(EX[i][0], EX[i][1], 2.0f) + 0.1f;
        o[n++] = (WCaster){v3(EX[i][0], 0, EX[i][1]), 0, 0, g - 1, g + EX[i][4], EX[i][2], EX[i][3], yaws[i], 1.0f, WC_BOX,
                           site[ARRAY_LEN(B) + i]};
    }
    return n;
}

// ---------------------------------------------------------------- lighthouse

void wb_build_lighthouse(V3* lamp_pos) {
    V3 b = g_spot[SPOT_LIGHTHOUSE];
    Mtx xf, l, m;
    mtx_trs(xf, b, 0, v3(1, 1, 1));
    GXColor white = rgb(244, 242, 236), red = rgb(176, 62, 54), stone = rgb(186, 178, 166), dark = rgb(58, 64, 72);
    if (g_wb_lod >= 2) {
        mtx_trs(l, v3(0, -0.4f, 0), 0, v3(2.6f, 1.0f, 2.6f)); mtx_mul(m, xf, l);
        wb_frustum(m, 1.04f, 1.0f, 8, color_scale(stone, 0.9f), stone, true);
        mtx_trs(l, v3(0, 0.6f, 0), 0, v3(1, 9.8f, 1)); mtx_mul(m, xf, l);
        wb_frustum(m, 2.0f, 1.45f, 8, white, white, false);
        mtx_trs(l, v3(0, 10.4f, 0), 0, v3(1, 1.2f, 1)); mtx_mul(m, xf, l);
        wb_frustum(m, 1.45f, 1.35f, 8, red, red, false);
        mtx_trs(l, v3(0, 11.6f, 0), 0, v3(1.9f, 0.2f, 1.9f)); mtx_mul(m, xf, l);
        mb_cylinder(m, 8, true, dark);
        mtx_trs(l, v3(0, 11.8f, 0), 0, v3(1.0f, 1.5f, 1.0f)); mtx_mul(m, xf, l);
        mb_cylinder(m, 8, false, rgb(230, 226, 200));
        mtx_trs(l, v3(0, 13.3f, 0), 0, v3(1.15f, 1.0f, 1.15f)); mtx_mul(m, xf, l);
        mb_cone(m, 8, false, red);
        *lamp_pos = mtx_apply(xf, v3(0, 12.9f, 0));
        return;
    }
    mtx_trs(l, v3(0, -0.4f, 0), 0, v3(2.6f, 1.0f, 2.6f)); mtx_mul(m, xf, l);
    wb_frustum(m, 1.04f, 1.0f, 18, color_scale(stone, 0.9f), stone, true);
    float h0 = 0.6f, H = 11.0f, rb = 2.0f, rt = 1.35f;
    wo_tube(v3_add(b, v3(0, h0, 0)), v3_add(b, v3(0, h0 + H, 0)), rb, rt, 1);
    wo_tube(v3_add(b, v3(0, h0 + H + 0.4f, 0)), v3_add(b, v3(0, h0 + H + 0.4f, 0)), 1.9f, 1.9f, 1);
    wo_tube(v3_add(b, v3(0, h0 + H + 1.0f, 0)), v3_add(b, v3(0, h0 + H + 2.2f, 0)), 1.15f, 1.15f, 1);
    mtx_trs(l, v3(0, h0, 0), 0, v3(1, H - 1.2f, 1)); mtx_mul(m, xf, l);
    wb_frustum(m, rb, lerpf(rb, rt, (H - 1.2f) / H), 18, white, white, false);
    mtx_trs(l, v3(0, h0 + H - 1.2f, 0), 0, v3(1, 1.2f, 1)); mtx_mul(m, xf, l);
    wb_frustum(m, lerpf(rb, rt, (H - 1.2f) / H), rt, 18, red, red, false);
    float gy = h0 + H;
    // corbelled gallery deck with railing
    mtx_trs(l, v3(0, gy - 0.35f, 0), 0, v3(1, 0.35f, 1)); mtx_mul(m, xf, l);
    wb_frustum(m, rt, 1.85f, 18, dark, dark, false);
    mtx_trs(l, v3(0, gy, 0), 0, v3(1.9f, 0.18f, 1.9f)); mtx_mul(m, xf, l);
    mb_cylinder(m, 18, true, dark);
    for (int i = 0; i < 20 && !g_wb_lod; i++) {
        float a = TAU_F * i / 20;
        wb_box_xf(xf, v3(sinf(a) * 1.8f, gy + 0.55f, cosf(a) * 1.8f), v3(0.045f, 0.75f, 0.045f), a, dark);
    }
    mtx_trs(l, v3(0, gy + 0.93f, 0), 0, v3(1, 1, 1)); mtx_mul(m, xf, l);
    mb_torus(m, 1.8f, 0.045f, 24, 4, dark);
    // lantern room: low wall, glazing bars, domed cap, vent ball
    mtx_trs(l, v3(0, gy + 0.18f, 0), 0, v3(1.12f, 0.45f, 1.12f)); mtx_mul(m, xf, l);
    mb_cylinder(m, 16, false, white);
    for (int i = 0; i < 8; i++) {
        float a = TAU_F * i / 8;
        wb_box_xf(xf, v3(sinf(a) * 1.0f, gy + 1.38f, cosf(a) * 1.0f), v3(0.07f, 1.5f, 0.07f), a, dark);
    }
    mtx_trs(l, v3(0, gy + 2.12f, 0), 0, v3(1.18f, 0.12f, 1.18f)); mtx_mul(m, xf, l);
    mb_cylinder(m, 16, true, dark);
    mtx_trs(l, v3(0, gy + 2.22f, 0), 0, v3(1.12f, 0.9f, 1.12f)); mtx_mul(m, xf, l);
    mb_hemisphere(m, 16, 5, red);
    mtx_trs(l, v3(0, gy + 3.18f, 0), 0, v3(0.17f, 0.17f, 0.17f)); mtx_mul(m, xf, l);
    mb_sphere(m, 8, 6, dark);
    mtx_trs(l, v3(0, gy + 3.3f, 0), 0, v3(0.03f, 0.6f, 0.03f)); mtx_mul(m, xf, l);
    mb_cylinder(m, 4, false, dark);
    // door with a small portico, and a column of narrow windows
    mtx_trs(l, v3(0, h0 + 0.95f, rb - 0.02f), 0, v3(1, 1, 1)); mtx_mul(m, xf, l);
    mb_rounded_box(m, v3(0.9f, 1.7f, 0.2f), 0.08f, 1, rgb(60, 98, 108));
    wb_box_xf(xf, v3(0, h0 + 1.95f, rb + 0.25f), v3(1.5f, 0.14f, 0.7f), 0, white);
    for (int s = -1; s <= 1; s += 2) wb_box_xf(xf, v3(s * 0.62f, h0 + 0.95f, rb + 0.48f), v3(0.14f, 1.9f, 0.14f), 0, white);
    wb_box_xf(xf, v3(0, h0 - 0.08f, rb + 0.55f), v3(1.6f, 0.16f, 1.0f), 0, stone);
    for (int i = 0; i < 3 && !g_wb_lod; i++) {
        float y = h0 + 3.6f + i * 2.4f, r = lerpf(rb, rt, (y - h0) / H) + 0.01f;
        wb_box_xf(xf, v3(0, y, r), v3(0.4f, 0.7f, 0.12f), 0, dark);
        wb_box_xf(xf, v3(0, y - 0.42f, r + 0.04f), v3(0.56f, 0.08f, 0.16f), 0, white);
    }
    *lamp_pos = mtx_apply(xf, v3(0, gy + 1.3f, 0));
}

// ---------------------------------------------------------------- pier

#define POST_R 0.105f
#define RAIL_OFF (POST_R + 0.03f)      // the rails are bolted to the sea side of the posts

// a square timber post with its corners and its top edge planed off
static void timber_post(float x, float z, float y0, float y1, GXColor col) {
    if (g_wb_lod) { wb_box(v3(x, (y0 + y1) * 0.5f, z), v3(POST_R * 1.9f, y1 - y0, POST_R * 1.9f), 0, col); return; }
    static const float OX[8] = {1, 1, 0.66f, -0.66f, -1, -1, -0.66f, 0.66f}, OZ[8] = {-0.66f, 0.66f, 1, 1, 0.66f, -0.66f, -1, -1};
    GXColor cap = color_scale(col, 1.18f);
    float y2 = y1 - 0.04f;
    V3 top[8];
    for (int k = 0; k < 8; k++) top[k] = v3(x + OX[k] * POST_R * 0.7f, y1, z + OZ[k] * POST_R * 0.7f);
    for (int k = 0; k < 8; k++) {
        int n = (k + 1) & 7;
        V3 a = v3(x + OX[n] * POST_R, y2, z + OZ[n] * POST_R), b = v3(x + OX[k] * POST_R, y2, z + OZ[k] * POST_R);
        wb_flat_quad(v3(a.x, y0, a.z), v3(b.x, y0, b.z), b, a, col);
        wb_flat_quad(a, b, top[k], top[n], cap);
    }
    wb_flat_quad(top[3], top[2], top[1], top[0], cap);
    wb_flat_quad(top[7], top[4], top[3], top[0], cap);
    wb_flat_quad(top[7], top[6], top[5], top[4], cap);
}

static void pier_rails(float xa, float za, float xb, float zb, GXColor col) {
    wb_beam(v3(xa, PIER_Y + 0.88f, za), v3(xb, PIER_Y + 0.88f, zb), 0.06f, 0.12f, col);
    wb_beam(v3(xa, PIER_Y + 0.46f, za), v3(xb, PIER_Y + 0.46f, zb), 0.045f, 0.1f, col);
}

void wb_build_pier(void) {
    V3 s = g_pier_start, e = g_spot[SPOT_PIER_END];
    float x0 = s.x, x1 = e.x - PIER_END_X * 0.5f, z0 = s.z;
    if (g_wb_lod >= 2) {
        wb_box(v3((x0 + x1) * 0.5f, PIER_Y - 0.25f, z0), v3(x1 - x0, 0.5f, PIER_W), 0, rgb(170, 144, 110));
        wb_box(v3(e.x, PIER_Y - 0.25f, e.z), v3(PIER_END_X, 0.5f, PIER_END_Z), 0, rgb(176, 150, 116));
        return;
    }
    GXColor post = rgb(112, 90, 72), beamc = rgb(128, 104, 82), rail = rgb(214, 204, 188);
    if (g_wb_lod) {
        wb_box(v3((x0 + x1) * 0.5f, PIER_Y - 0.05f, z0), v3(x1 - x0, 0.1f, PIER_W), 0, rgb(180, 152, 116));
        wb_box(v3(e.x, PIER_Y - 0.05f, e.z), v3(PIER_END_X, 0.1f, PIER_END_Z), 0, rgb(184, 156, 120));
    }
    // a dark deck slab carries the sides; each plank is just its top face, the joints between
    // them are the slab showing through
    if (!g_wb_lod) {
        GXColor joint = rgb(112, 92, 72);
        // a lip past the planks, or the joints end in notches of bright sea
        wb_box(v3((x0 + x1) * 0.5f, PIER_Y - 0.09f, z0), v3(x1 - x0, 0.1f, PIER_W + 0.16f), 0, joint);
        wb_box(v3(e.x, PIER_Y - 0.09f, e.z), v3(PIER_END_X + 0.16f, 0.1f, PIER_END_Z + 0.16f), 0, joint);
    }
    int n = g_wb_lod ? 0 : (int)((x1 - x0) / 0.34f);
    for (int i = 0; i < n; i++) {
        float x = x0 + (i + 0.5f) * (x1 - x0) / n;
        u32 h = wt_hash(i, 4242);
        GXColor c = wb_vary(rgb(184, 156, 120), h, 0.07f);
        float hw = PIER_W * 0.5f + (h01(h >> 8) - 0.5f) * 0.04f, zo = (h01(h) - 0.5f) * 0.04f;
        wb_top_quad(x - 0.15f, z0 + zo - hw, x + 0.15f, z0 + zo + hw, PIER_Y, c);
    }
    int nd = g_wb_lod ? 0 : (int)(PIER_END_X / 0.34f);
    for (int i = 0; i < nd; i++) {
        float x = e.x - PIER_END_X * 0.5f + (i + 0.5f) * PIER_END_X / nd;
        u32 h = wt_hash(i, 777);
        wb_top_quad(x - 0.15f, e.z - PIER_END_Z * 0.5f, x + 0.15f, e.z + PIER_END_Z * 0.5f, PIER_Y, wb_vary(rgb(188, 160, 124), h, 0.06f));
    }
    for (int k = -1; k <= 1; k += 2) {
        float zz = z0 + k * (PIER_W * 0.5f - 0.2f);
        wb_beam(v3(x0, PIER_Y - 0.2f, zz), v3(x1, PIER_Y - 0.2f, zz), 0.12f, 0.16f, beamc);
        wb_beam(v3(e.x - PIER_END_X * 0.5f, PIER_Y - 0.2f, e.z + k * PIER_END_Z * 0.5f), v3(e.x + PIER_END_X * 0.5f, PIER_Y - 0.2f, e.z + k * PIER_END_Z * 0.5f), 0.2f, 0.1f, beamc);
        wb_beam(v3(e.x + k * PIER_END_X * 0.5f, PIER_Y - 0.2f, e.z - PIER_END_Z * 0.5f), v3(e.x + k * PIER_END_X * 0.5f, PIER_Y - 0.2f, e.z + PIER_END_Z * 0.5f), 0.2f, 0.1f, beamc);
    }
    const float top = PIER_Y + 0.98f, zw = PIER_W * 0.5f + 0.04f;
    float ex0 = e.x - PIER_END_X * 0.5f + 0.12f, ex1 = e.x + PIER_END_X * 0.5f - 0.12f;
    float ez0 = e.z - PIER_END_Z * 0.5f + 0.12f, ez1 = e.z + PIER_END_Z * 0.5f - 0.12f;
    for (int i = 0; i < 6; i++)
        for (int k = -1; k <= 1; k += 2) {
            // the last pair stands where the walkway meets the end deck
            float x = i < 5 ? x0 + 1.0f + i * 2.4f : ex0, z = z0 + k * zw;
            timber_post(x, z, wt_height(x, z) - 0.4f, top, wb_vary(post, wt_hash(i * 2 + (k > 0), 31), 0.05f));
        }
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 4; j++) {
            float x = lerpf(ex0, ex1, i / 4.0f), z = lerpf(ez0, ez1, j / 3.0f);
            bool edge = i == 0 || i == 4 || j == 0 || j == 3;
            if (i == 0 && j > 0 && j < 3) continue;      // the way in
            float g = wt_height(x, z) - 0.4f;
            if (edge) timber_post(x, z, g, top, wb_vary(post, wt_hash(i * 4 + j, 37), 0.05f));
            else wb_pole(v3(x, g, z), v3(x, PIER_Y - 0.1f, z), 0.14f, 0.13f, 6, post, post, false);
        }
    float rx0 = ex0 - RAIL_OFF, rx1 = ex1 + RAIL_OFF, rz0 = ez0 - RAIL_OFF, rz1 = ez1 + RAIL_OFF;
    for (int k = -1; k <= 1; k += 2) {
        float zr = z0 + k * (zw + RAIL_OFF), zo = k < 0 ? rz0 : rz1;
        pier_rails(x0 + 1.0f - POST_R, zr, rx0, zr, rail);
        pier_rails(rx0, zr - k * 0.03f, rx0, zo, rail);
        pier_rails(rx0 - 0.03f, zo, rx1 + 0.03f, zo, rail);
    }
    pier_rails(rx1, rz0, rx1, rz1, rail);
    // steps down to the sand
    for (int i = 0; i < 4; i++) {
        float y = PIER_Y - 0.26f * (i + 1);
        wb_box(v3(x0 - 0.3f - i * 0.4f, y - 0.05f, z0), v3(0.4f, 0.1f, PIER_W - 0.1f), 0, wb_vary(rgb(184, 156, 120), wt_hash(i, 99), 0.05f));
    }
    for (int k = -1; k <= 1; k += 2)
        wb_beam(v3(x0 + 0.05f, PIER_Y - 0.05f, z0 + k * (PIER_W * 0.5f - 0.1f)), v3(x0 - 1.7f, PIER_Y - 1.1f, z0 + k * (PIER_W * 0.5f - 0.1f)), 0.1f, 0.14f, beamc);
    // mooring bollards and a life ring on the east rail
    for (int k = 0; k < 3 && !g_wb_lod; k++) {
        V3 p = v3(ex1 - 0.2f - k * 0.01f, PIER_Y, ez0 + 1.5f + k * 4.5f);
        wb_pole(p, v3_add(p, v3(0, 0.45f, 0)), 0.13f, 0.12f, 8, rgb(70, 74, 80), rgb(70, 74, 80), true);
    }
    Mtx m;
    mtx_trs_euler(m, v3(ex1 + 0.01f, PIER_Y + 0.62f, e.z - 1.0f), v3(0, PI_F * 0.5f, PI_F * 0.5f), v3(1, 1, 1));
    mb_torus(m, 0.34f, 0.09f, 14, 6, rgb(220, 86, 70));
}

// ---------------------------------------------------------------- boats



// ---------------------------------------------------------------- bridge

// where the lighthouse trail crosses the river: both ends stand on dry ground
bool wb_bridge_span(V3* e0, V3* e1, float* rise) {
    float best = 1e9f, bt = 0, total = 0;
    V3 c = v3(0, 0, 0), flow = v3(0, 0, 1), dir;
    for (int i = 0; i + 1 < WT_RIVER_N; i++) total += v3_dist_xz(v3(g_river[i].x, 0, g_river[i].z), v3(g_river[i + 1].x, 0, g_river[i + 1].z));
    for (int k = 0; k <= 200; k++) {
        float t = k / 200.0f, acc = 0;
        for (int i = 0; i + 1 < WT_RIVER_N; i++) {
            V3 a = v3(g_river[i].x, 0, g_river[i].z), b = v3(g_river[i + 1].x, 0, g_river[i + 1].z);
            float l = v3_dist_xz(a, b);
            if (acc + l >= t * total) {
                V3 p = v3_lerp(a, b, (t * total - acc) / l);
                float d = wt_trail_dist(p.x, p.z);
                if (d < best) { best = d; c = p; bt = t; flow = v3_norm(v3_sub(b, a)); }
                break;
            }
            acc += l;
        }
    }
    dir = wt_trail_dir(c.x, c.z);
    float half = wt_river_half(bt) / maxf(fabsf(dir.x * flow.z - dir.z * flow.x), 0.5f) + 0.9f, ext[2];
    for (int q = 0; q < 2; q++)
        for (ext[q] = half; ext[q] < half + 5; ext[q] += 0.2f) {
            V3 p = v3_add(c, v3_scale(dir, q ? ext[q] : -ext[q]));
            if (wt_height(p.x, p.z) > maxf(0.6f, wt_river_level(bt) - 0.5f)) break;
        }
    *e0 = v3_sub(c, v3_scale(dir, ext[0]));
    *e1 = v3_add(c, v3_scale(dir, ext[1]));
    e0->y = wt_height(e0->x, e0->z) + 0.02f;
    e1->y = wt_height(e1->x, e1->z) + 0.02f;
    *rise = maxf(wt_river_level(bt) + 1.35f - (e0->y + e1->y) * 0.5f, 0.7f);
    return best < 4;
}
// the walking surface at s (0..1) along the span
V3 wb_bridge_at(V3 e0, V3 e1, float rise, float s) {
    V3 p = v3_lerp(e0, e1, s);
    p.y += rise * (1 - (2 * s - 1) * (2 * s - 1));
    return p;
}

void wb_build_bridge(void) {
    V3 e0, e1;
    float rise;
    wb_bridge_span(&e0, &e1, &rise);
    V3 dir = v3_norm(v3(e1.x - e0.x, 0, e1.z - e0.z)), side = v3(dir.z, 0, -dir.x);
    float len = v3_dist_xz(e0, e1);
    GXColor plank = rgb(176, 146, 108), beam = rgb(120, 96, 74), rail = rgb(200, 184, 156);
    if (g_wb_lod >= 2) {
        for (int k = 0; k < 6; k++) wb_beam(wb_bridge_at(e0, e1, rise, k / 6.0f), wb_bridge_at(e0, e1, rise, (k + 1) / 6.0f), 2.0f, 0.2f, plank);
        return;
    }
    V3 mid = v3_lerp(e0, e1, 0.5f);
    wo_house(v3(mid.x, wb_bridge_at(e0, e1, rise, 0.3f).y + 0.9f, mid.z), 1.9f, len * 0.7f, atan2f(dir.x, dir.z), 0);
    const int N = g_wb_lod ? 8 : 10;
    V3 deck[11], line[11];
    for (int k = 0; k <= N; k++) deck[k] = v3_sub(wb_bridge_at(e0, e1, rise, (float)k / N), v3(0, 0.1f, 0));
    // one dark bed under the planks; from a distance it is the whole deck
    bar(deck, N + 1, 1.84f, g_wb_lod ? 0.2f : 0.06f, g_wb_lod ? plank : color_scale(beam, 0.6f), beam, BAR_TOP | BAR_UNDER);
    int np = g_wb_lod ? 0 : (int)(len / 0.27f);
    for (int k = 0; k < np; k++) {
        V3 a = wb_bridge_at(e0, e1, rise, (float)k / np), b = wb_bridge_at(e0, e1, rise, (k + 1.0f) / np);
        V3 t = v3_scale(v3_sub(b, a), 0.465f), dn = v3_scale(v3_norm(v3_cross(side, t)), 0.07f), c = v3_lerp(a, b, 0.5f);
        V3 w = v3_scale(side, 0.93f + 0.035f * h01(wt_hash(k, 17)));
        GXColor col = wb_vary(plank, wt_hash(k, 61), 0.08f);
        V3 l0 = v3_sub(v3_sub(c, w), t), l1 = v3_add(v3_sub(c, w), t), r1 = v3_add(v3_add(c, w), t), r0 = v3_sub(v3_add(c, w), t);
        wb_flat_quad(l0, l1, r1, r0, col);
        wb_flat_quad(r0, r1, v3_add(r1, dn), v3_add(r0, dn), color_scale(col, 0.85f));
        wb_flat_quad(v3_add(l0, dn), v3_add(l1, dn), l1, l0, color_scale(col, 0.85f));
    }
    for (int sd = -1; sd <= 1; sd += 2) {
        V3 off = v3_scale(side, sd * 0.86f);
        static const struct { float y, w, h; } BAR[3] = {{0.92f, 0.06f, 0.09f}, {0.5f, 0.04f, 0.05f}, {-0.17f, 0.12f, 0.22f}};
        for (int r = 0; r < (g_wb_lod ? 2 : 3); r++) {
            for (int k = 0; k <= N; k++) line[k] = v3_add(wb_bridge_at(e0, e1, rise, (float)k / N), v3_add(off, v3(0, BAR[r].y, 0)));
            bar(line, N + 1, BAR[r].w, BAR[r].h, r < 2 ? rail : beam, r < 2 ? rail : beam, r == 2 ? BAR_UNDER : g_wb_lod && r ? 0 : BAR_UNDER | BAR_TOP);
        }
        for (int k = 0; k <= N; k += 2) {
            V3 p = v3_add(wb_bridge_at(e0, e1, rise, (float)k / N), off);
            wb_pole(v3_add(p, v3(0, -0.2f, 0)), v3_add(p, v3(0, 0.95f, 0)), 0.055f, 0.048f, g_wb_lod ? 3 : 5, beam, beam, false);
        }
        // legs where the banks take the load
        for (int q = 0; q < 2; q++) {
            V3 p = v3_add(wb_bridge_at(e0, e1, rise, q ? 0.8f : 0.2f), off);
            wb_pole(v3(p.x, wt_height(p.x, p.z) - 0.4f, p.z), v3(p.x, p.y - 0.1f, p.z), 0.09f, 0.08f, g_wb_lod ? 4 : 6, beam, beam, false);
        }
    }
}

// ---------------------------------------------------------------- hotel, court, roads, marina

// four-storey resort hotel facing the marina: balconies on every floor, a roof terrace rail
void wb_build_hotel(void) {
    V3 p = v3(-46.0f, 3.1f, 30.0f);
    float W = 12.0f, D = 6.0f, fh = 2.6f;
    int floors = 4;
    Mtx xf;
    mtx_trs(xf, p, PI_F * 0.5f, v3(1, 1, 1));
    GXColor wall = rgb(242, 238, 228), trim = rgb(200, 196, 188), rail = rgb(70, 76, 84);
    if (g_wb_lod >= 2) {
        GXColor glass = rgb(66, 80, 94);
        wb_box_xf(xf, v3(0, -0.6f, 0), v3(W + 0.6f, 1.4f, D + 0.6f), 0, rgb(176, 168, 156));
        wb_box_xf(xf, v3(0, fh * floors * 0.5f, 0), v3(W, fh * floors, D), 0, wall);
        face_quad(xf, v3(0, 1.15f, D * 0.5f + 0.02f), v3(0, 0, 1), 5.0f, 1.8f, glass);
        for (int f = 0; f < floors; f++) {
            if (f > 0) {
                face_quad(xf, v3(0, f * fh + 1.1f, D * 0.5f + 0.02f), v3(0, 0, 1), W - 1.4f, 1.6f, glass);
                wb_box_xf(xf, v3(0, f * fh + 0.1f, D * 0.5f + 0.5f), v3(W - 0.6f, 0.12f, 1.0f), 0, trim);
            }
            face_quad(xf, v3(0, f * fh + 1.3f, -D * 0.5f - 0.02f), v3(0, 0, -1), W - 1.6f, 1.1f, glass);
            for (int s = -1; s <= 1; s += 2) face_quad(xf, v3(s * (W * 0.5f + 0.02f), f * fh + 1.3f, 0), v3(s, 0, 0), D - 2.0f, 1.0f, glass);
        }
        wb_box_xf(xf, v3(0, fh * floors + 0.1f, 0), v3(W + 0.7f, 0.22f, D + 0.7f), 0, trim);
        wb_box_xf(xf, v3(-W * 0.18f, fh * floors + 1.4f, -0.4f), v3(W * 0.55f, 2.4f, D * 0.6f), 0, wall);
        return;
    }
    wb_box_xf(xf, v3(0, -0.6f, 0), v3(W + 0.6f, 1.4f, D + 0.6f), 0, rgb(176, 168, 156));
    wb_box_xf(xf, v3(0, fh * floors * 0.5f, 0), v3(W, fh * floors, D), 0, wall);
    // walls and parapet, balconies, lobby canopy, top floor, pergola
    static const float SHAPE[5][5] = {{0, 0, 12.4f, 6.4f, 10.9f}, {0, 3.5f, 11.3f, 1.0f, 8.5f}, {0, 3.9f, 6.0f, 1.8f, 2.4f},
                                      {-2.16f, -0.4f, 7.1f, 4.1f, 13.2f}, {4.15f, 0.6f, 2.9f, 2.6f, 13.0f}};
    for (int k = 0; k < ARRAY_LEN(SHAPE); k++)
        wo_house(mtx_apply(xf, v3(SHAPE[k][0], SHAPE[k][4], SHAPE[k][1])), SHAPE[k][2], SHAPE[k][3], PI_F * 0.5f, 0);
    for (int f = 0; f <= floors; f++) wb_box_xf(xf, v3(0, f * fh, 0), v3(W + 0.12f, 0.16f, D + 0.12f), 0, trim);
    // ground floor: glazed lobby with a canopy
    V3 g = mtx_apply(xf, v3(0, 1.15f, D * 0.5f + (g_wb_lod ? 0.01f : 0.05f)));
    if (g_wb_lod) wb_box(g, v3(5.0f, 1.8f, 0.06f), PI_F * 0.5f, rgb(70, 86, 102));
    else wp_add_glass(g, v3(5.0f, 1.8f, 0.03f), PI_F * 0.5f);
    wb_box_xf(xf, v3(0, 2.3f, D * 0.5f + 0.9f), v3(6.0f, 0.14f, 1.8f), 0, rgb(58, 96, 140));
    for (int s = -1; s <= 1; s += 2) wb_box_xf(xf, v3(s * 2.8f, 1.15f, D * 0.5f + 1.7f), v3(0.1f, 2.3f, 0.1f), 0, rail);
    // upper floors: a balcony and french window per bay on the sea side
    for (int f = 1; f < floors; f++)
        for (int b = 0; b < 5; b++) {
            float x = -W * 0.5f + 1.2f + b * (W - 2.4f) / 4, y = f * fh;
            V3 wc = mtx_apply(xf, v3(x, y + 1.1f, D * 0.5f + (g_wb_lod ? 0.01f : 0.05f)));
            if (g_wb_lod) wb_box(wc, v3(1.0f, 1.6f, 0.06f), PI_F * 0.5f, rgb(70, 86, 102));
            else wp_add_glass(wc, v3(1.0f, 1.6f, 0.03f), PI_F * 0.5f);
            wb_box_xf(xf, v3(x, y + 0.1f, D * 0.5f + 0.5f), v3(1.7f, 0.12f, 1.0f), 0, trim);
            if (!g_wb_lod) {
                wb_box_xf(xf, v3(x, y + 0.65f, D * 0.5f + 0.98f), v3(1.7f, 0.06f, 0.06f), 0, rail);
                for (int k = 0; k < 5; k++) wb_box_xf(xf, v3(x - 0.8f + k * 0.4f, y + 0.4f, D * 0.5f + 0.98f), v3(0.04f, 0.5f, 0.04f), 0, rail);
            }
        }
    // back and side windows
    for (int f = 0; f < floors && !g_wb_lod; f++)
        for (int b = 0; b < 5; b++) {
            float x = -W * 0.5f + 1.2f + b * (W - 2.4f) / 4;
            wb_box_xf(xf, v3(x, f * fh + 1.3f, -D * 0.5f - 0.02f), v3(0.8f, 1.1f, 0.05f), 0, rgb(70, 86, 102));
        }
    // pilasters between the bays and at the corners carry the facade up to a cornice
    for (int b = 0; b <= 4; b++) {
        float x = -W * 0.5f + 0.3f + b * (W - 0.6f) / 4;
        wb_box_xf(xf, v3(x, fh * floors * 0.5f, D * 0.5f + 0.08f), v3(0.32f, fh * floors, 0.16f), 0, color_scale(wall, 0.95f));
        wb_box_xf(xf, v3(x, fh * floors * 0.5f, -D * 0.5f - 0.08f), v3(0.32f, fh * floors, 0.16f), 0, color_scale(wall, 0.95f));
    }
    wb_box_xf(xf, v3(0, fh * floors + 0.1f, 0), v3(W + 0.7f, 0.22f, D + 0.7f), 0, trim);
    // a set-back top floor with its own terrace under a pergola of slats
    float tf = fh * floors + 0.2f;
    wb_box_xf(xf, v3(-W * 0.18f, tf + 1.2f, -0.4f), v3(W * 0.55f, 2.4f, D * 0.6f), 0, wall);
    for (int k = 0; k < 4 && !g_wb_lod; k++)
        wb_box_xf(xf, v3(-W * 0.18f - W * 0.2f + k * W * 0.13f, tf + 1.6f, D * 0.5f * 0.6f - 0.4f + 0.02f), v3(0.9f, 1.4f, 0.04f), 0, rgb(70, 86, 102));
    wb_box_xf(xf, v3(-W * 0.18f, tf + 2.5f, -0.4f), v3(W * 0.55f + 0.5f, 0.16f, D * 0.6f + 0.5f), 0, trim);
    for (int k = 0; k < 7 && !g_wb_lod; k++)
        wb_box_xf(xf, v3(W * 0.22f + k * 0.45f - 1.35f + 1.5f, tf + 2.3f, 0.6f), v3(0.08f, 0.1f, 2.6f), 0, rgb(160, 122, 88));
    // roof: parapet, terrace rail and a blue water tank
    wb_box_xf(xf, v3(0, fh * floors + 0.25f, 0), v3(W + 0.2f, 0.5f, D + 0.2f), 0, trim);
    wb_box_xf(xf, v3(0, fh * floors + 0.52f, 0), v3(W - 0.4f, 0.06f, D - 0.4f), 0, rgb(186, 120, 90));
    Mtx l, m;
    mtx_trs(l, v3(W * 0.3f, fh * floors + 0.5f, -1.2f), 0, v3(0.8f, 1.0f, 0.8f));
    mtx_mul(m, xf, l);
    mb_cylinder(m, 10, true, rgb(84, 120, 150));
}

// a hard court with white lines, a net and a low fence
void wb_build_court(void) {
    V3 c = v3(-62.0f, 2.9f, 8.0f);
    float L = 14.0f, W = 7.0f, y = c.y + 0.04f;
    wb_box(v3(c.x, y - 0.05f, c.z), v3(W + 3.0f, 0.1f, L + 4.0f), 0, rgb(166, 92, 74));
    wb_box(v3(c.x, y + 0.01f, c.z), v3(W, 0.1f, L), 0, rgb(64, 112, 108));
    GXColor line = rgb(240, 240, 236);
    for (int s = -1; s <= 1; s += 2) {
        wb_box(v3(c.x + s * W * 0.5f, y + 0.07f, c.z), v3(0.1f, 0.02f, L), 0, line);
        wb_box(v3(c.x, y + 0.07f, c.z + s * L * 0.5f), v3(W, 0.02f, 0.1f), 0, line);
        wb_box(v3(c.x, y + 0.07f, c.z + s * L * 0.27f), v3(W * 0.76f, 0.02f, 0.08f), 0, line);
        wb_box(v3(c.x + s * W * 0.38f, y + 0.07f, c.z), v3(0.08f, 0.02f, L), 0, line);
    }
    wb_box(v3(c.x, y + 0.07f, c.z), v3(0.08f, 0.02f, L * 0.54f), 0, line);
    // net
    for (int s = -1; s <= 1; s += 2) wb_pole(v3(c.x + s * (W * 0.5f + 0.4f), y, c.z), v3(c.x + s * (W * 0.5f + 0.4f), y + 0.9f, c.z), 0.05f, 0.05f, 6, rgb(60, 66, 70), rgb(60, 66, 70), true);
    wb_box(v3(c.x, y + 0.5f, c.z), v3(W + 0.8f, 0.7f, 0.03f), 0, rgb(48, 52, 56));
    wb_box(v3(c.x, y + 0.86f, c.z), v3(W + 0.8f, 0.08f, 0.05f), 0, line);
    // fence posts and rails around the apron
    GXColor fence = rgb(76, 104, 92);
    float hx = (W + 3.0f) * 0.5f, hz = (L + 4.0f) * 0.5f;
    V3 cr[4] = {{c.x - hx, 0, c.z - hz}, {c.x + hx, 0, c.z - hz}, {c.x + hx, 0, c.z + hz}, {c.x - hx, 0, c.z + hz}};
    for (int k = 0; k < 4; k++) {
        V3 a = cr[k], b = cr[(k + 1) % 4];
        int n = (int)(v3_dist_xz(a, b) / 2.2f);
        for (int i = 0; i <= n; i++) {
            V3 q = v3_lerp(a, b, (float)i / n);
            wb_pole(v3(q.x, y - 0.1f, q.z), v3(q.x, y + 1.6f, q.z), 0.04f, 0.04f, 4, fence, fence, false);
        }
        wb_beam(v3(a.x, y + 1.6f, a.z), v3(b.x, y + 1.6f, b.z), 0.05f, 0.05f, fence);
        wb_beam(v3(a.x, y + 0.5f, a.z), v3(b.x, y + 0.5f, b.z), 0.04f, 0.04f, fence);
    }
}

// paved roads with raised curbs following the ground
void wb_build_roads(void) {
    int n;
    const float* pts = wt_road_pts(&n);
    GXColor curb = rgb(196, 190, 180);
    V3 path[64], line[64];
    for (int i = 0, start = 0; i <= n; i++) {
        if (i < n && pts[i * 2] < 1e8f) continue;
        int m = 0;
        for (int k = start; k + 1 < i; k++) {
            V3 a = v3(pts[k * 2], 0, pts[k * 2 + 1]), b = v3(pts[k * 2 + 2], 0, pts[k * 2 + 3]);
            int steps = (int)(v3_dist_xz(a, b) / 1.5f) + 1;
            for (int s = k > start; s <= steps && m < 64; s++) path[m++] = v3_lerp(a, b, (float)s / steps);
        }
        for (int e = -1; e <= 1; e += 2) {
            for (int k = 0; k < m; k++) {
                V3 t = v3_norm(v3_sub(path[k + 1 < m ? k + 1 : k], path[k ? k - 1 : 0])), q = v3_add(path[k], v3_scale(v3(-t.z, 0, t.x), e * 1.65f));
                // the kerb runs down into the ground at both ends of the road
                float end = minf(v3_dist_xz(path[k], path[0]), v3_dist_xz(path[k], path[m - 1]));
                q.y = world_island_height(q.x, q.z) + lerpf(-0.1f, 0.07f, smoothstep(0, 2, end));
                line[k] = q;
            }
            bar(line, m, 0.26f, 0.16f, curb, color_scale(curb, 0.92f), BAR_TOP);
        }
        start = i + 1;
    }
}

// floating docks in the cove: a spine from the quay with finger berths either side
void wb_build_marina(void) {
    GXColor deck = rgb(176, 150, 118), quay = rgb(186, 178, 164), post = rgb(100, 84, 70);
    float y = 0.45f;
    if (g_wb_lod >= 2) {
        wb_box(v3(-28, 0.5f, 32.2f), v3(13, 1.6f, 2.4f), 0, quay);
        wb_box(v3(-28, y, 40.5f), v3(2.0f, 0.3f, 14.2f), 0, deck);
        (void)post;
        return;
    }
    wo_house(v3(-28, 1.42f, 32.2f), 13.2f, 2.6f, 0, 0);
    wo_house(v3(-28, 0.51f, 40.5f), 2.0f, 14.2f, 0, 0);
    // stone quay along the north shore
    wb_box(v3(-28, 0.5f, 32.2f), v3(13, 1.6f, 2.4f), 0, quay);
    wb_box(v3(-28, 1.36f, 32.2f), v3(13.2f, 0.12f, 2.6f), 0, rgb(200, 194, 182));
    // spine
    for (float z = 33.4f; z < 47.5f; z += 0.5f) {
        if (g_wb_lod) break;
        wb_box(v3(-28, y, z + 0.25f), v3(2.0f, 0.12f, 0.44f), 0, wb_vary(deck, wt_hash((int)(z * 4), 5), 0.06f));
    }
    if (g_wb_lod) wb_box(v3(-28, y, 40.5f), v3(2.0f, 0.12f, 14.2f), 0, deck);
    wb_box(v3(-28, y - 0.25f, 40.5f), v3(1.8f, 0.4f, 14.0f), 0, rgb(200, 200, 196));
    // ramp up to the quay
    wb_beam(v3(-28, y, 33.4f), v3(-28, 1.4f, 31.2f), 1.4f, 0.1f, deck);
    // fingers
    for (int k = 0; k < 2; k++)
        for (int s = -1; s <= 1; s += 2) {
            float z = 36.0f + k * 6.0f;
            wb_box(v3(-28 + s * 2.6f, y, z), v3(3.4f, 0.12f, 0.9f), 0, deck);
            wb_box(v3(-28 + s * 2.6f, y - 0.25f, z), v3(3.2f, 0.4f, 0.8f), 0, rgb(200, 200, 196));
            for (int q = 0; q < 2; q++) {
                V3 pp = v3(-28 + s * (1.2f + q * 2.8f), 0, z + 0.55f);
                wb_pole(v3(pp.x, -2.0f, pp.z), v3(pp.x, 1.3f, pp.z), 0.12f, 0.11f, 6, post, post, true);
            }
        }
    for (float z = 34.0f; z < 48.0f; z += 4.6f)
        for (int s = -1; s <= 1; s += 2) wb_pole(v3(-28 + s * 1.1f, -2.0f, z), v3(-28 + s * 1.1f, 1.3f, z), 0.12f, 0.11f, 6, post, post, true);
}

// a lofted hull: stations along the length (z, stern to bow), each a full round-bilged section
// that narrows to a raised, pointed bow. painted in horizontal bands with their own vertices so
// the stripes stay crisp: gunwale band, topsides, a waterline boot stripe, bottom paint
typedef struct { float len, beam, depth, free, wl; GXColor band, hull, stripe, bottom, deck; bool open; } Hull;

static float hull_w(const Hull* h, float t) {
    float w = t < 0.42f ? lerpf(0.8f, 1.0f, sinf(PI_F * 0.5f * t / 0.42f)) : powf(maxf(cosf((t - 0.42f) / 0.58f * PI_F * 0.5f), 0), 0.75f);
    return h->beam * 0.5f * w;
}
static float hull_top(const Hull* h, float t) { return h->free + 0.22f * h->free * smoothstep(0.55f, 1.0f, t); }
static float hull_keel(const Hull* h, float t) { return -h->depth * (t < 0.75f ? 1.0f : lerpf(1.0f, 0.35f, (t - 0.75f) / 0.25f)); }

// point on the hull skin: station t, height y, side +-1
static V3 hull_pt(const Hull* h, float t, float y, float side, V3* nrm) {
    float top = hull_top(h, t), keel = hull_keel(h, t), w = hull_w(h, t);
    float u = saturate((top - y) / maxf(top - keel, 0.01f));
    float f = powf(maxf(1 - powf(u, 2.4f), 0), 0.5f);
    float z = lerpf(-h->len * 0.5f, h->len * 0.5f, t);
    if (nrm) *nrm = v3_norm(v3(side * f, -u * 0.9f, t > 0.6f ? (t - 0.6f) * 1.6f : -0.1f * (t < 0.05f)));
    return v3(side * w * f, y, z);
}

static void hull_quad(V3 a, V3 b, V3 c, V3 d, V3 na, V3 nb, V3 nc, V3 nd, GXColor col, V3 outward) {
    V3 fn = v3_cross(v3_sub(b, a), v3_sub(c, a));
    u16 ia = mb_vert(a, na, col), ib = mb_vert(b, nb, col), ic = mb_vert(c, nc, col), id = mb_vert(d, nd, col);
    if (v3_dot(fn, outward) >= 0) mb_quad(ia, ib, ic, id);
    else mb_quad(ia, id, ic, ib);
}

static void wb_hull(const Hull* h) {
    enum { NS = 9 };
    // band edges as fractions between the waterline and the gunwale / keel
    for (int side = -1; side <= 1; side += 2)
        for (int i = 0; i < NS; i++) {
            float t0 = (float)i / NS, t1 = (float)(i + 1) / NS;
            float lv0[6], lv1[6];
            float tops[2] = {hull_top(h, t0), hull_top(h, t1)}, keels[2] = {hull_keel(h, t0), hull_keel(h, t1)};
            for (int k = 0; k < 2; k++) {
                float* lv = k ? lv1 : lv0;
                lv[0] = tops[k];
                lv[1] = tops[k] - 0.07f;
                lv[2] = h->wl + 0.12f;
                lv[3] = h->wl;
                lv[4] = lerpf(h->wl, keels[k], 0.55f);
                lv[5] = keels[k];
            }
            static const int BAND[5] = {0, 1, 2, 3, 3};
            for (int q = 0; q < 5; q++) {
                GXColor col = BAND[q] == 0 ? h->band : BAND[q] == 1 ? h->hull : BAND[q] == 2 ? h->stripe : h->bottom;
                if (q == 1) col = color_lerp(h->hull, h->band, 0.0f);
                V3 na, nb, nc, nd;
                V3 a = hull_pt(h, t0, lv0[q], side, &na), b = hull_pt(h, t0, lv0[q + 1], side, &nb);
                V3 c = hull_pt(h, t1, lv1[q + 1], side, &nc), d = hull_pt(h, t1, lv1[q], side, &nd);
                V3 out = v3_add(v3((float)side, 0, 0), v3_scale(na, 0.5f));
                hull_quad(a, b, c, d, na, nb, nc, nd, col, out);
            }
        }
    // the stern is closed band by band, so its stripes meet the sides'
    float top = hull_top(h, 0), keel = hull_keel(h, 0);
    float lv[6] = {top, top - 0.07f, h->wl + 0.12f, h->wl, lerpf(h->wl, keel, 0.55f), keel};
    GXColor bc[5] = {h->band, h->hull, h->stripe, h->bottom, h->bottom};
    V3 aft = v3(0, 0, -1);
    for (int q = 0; q < 5; q++)
        hull_quad(hull_pt(h, 0, lv[q], -1, NULL), hull_pt(h, 0, lv[q + 1], -1, NULL), hull_pt(h, 0, lv[q + 1], 1, NULL), hull_pt(h, 0, lv[q], 1, NULL),
                  aft, aft, aft, aft, bc[q], aft);
    if (h->open) {
        // open boat: a darker inner skin and a floor of boards
        V3 fw = v3(0, 0, 1), in0 = v3(0, 0, 0.03f);
        hull_quad(v3_add(hull_pt(h, 0, top, -0.92f, NULL), in0), v3_add(hull_pt(h, 0, h->wl - 0.05f, -0.92f, NULL), in0), v3_add(hull_pt(h, 0, h->wl - 0.05f, 0.92f, NULL), in0),
                  v3_add(hull_pt(h, 0, top, 0.92f, NULL), in0), fw, fw, fw, fw, color_scale(h->deck, 0.8f), fw);
        for (int side = -1; side <= 1; side += 2)
            for (int i = 0; i < NS; i++) {
                float t0 = (float)i / NS, t1 = (float)(i + 1) / NS;
                V3 na, nb, nc, nd;
                V3 a = hull_pt(h, t0, hull_top(h, t0), side * 0.92f, &na), b = hull_pt(h, t0, h->wl - 0.05f, side * 0.92f, &nb);
                V3 c = hull_pt(h, t1, h->wl - 0.05f, side * 0.92f, &nc), d = hull_pt(h, t1, hull_top(h, t1), side * 0.92f, &nd);
                V3 in = v3((float)-side, 0.2f, 0);
                hull_quad(a, b, c, d, v3_scale(na, -1), v3_scale(nb, -1), v3_scale(nc, -1), v3_scale(nd, -1), color_scale(h->deck, 0.85f), in);
            }
        for (int i = 0; i < NS; i++) {
            float t0 = (float)i / NS, t1 = (float)(i + 1) / NS;
            V3 a = hull_pt(h, t0, h->wl - 0.05f, -0.92f, NULL), b = hull_pt(h, t1, h->wl - 0.05f, -0.92f, NULL);
            V3 c = hull_pt(h, t1, h->wl - 0.05f, 0.92f, NULL), d = hull_pt(h, t0, h->wl - 0.05f, 0.92f, NULL);
            V3 up = v3(0, 1, 0);
            hull_quad(a, b, c, d, up, up, up, up, h->deck, up);
        }
        return;
    }
    // deck, set a little under the gunwale with a darker margin
    for (int i = 0; i < NS; i++) {
        float t0 = (float)i / NS, t1 = (float)(i + 1) / NS;
        float y0 = hull_top(h, t0) - 0.05f, y1 = hull_top(h, t1) - 0.05f;
        V3 a = hull_pt(h, t0, y0, -0.96f, NULL), b = hull_pt(h, t1, y1, -0.96f, NULL);
        V3 c = hull_pt(h, t1, y1, 0.96f, NULL), d = hull_pt(h, t0, y0, 0.96f, NULL);
        V3 up = v3(0, 1, 0);
        hull_quad(a, b, c, d, up, up, up, up, h->deck, up);
    }
}

void wb_build_sailboat(void) {
    GXColor mast = rgb(230, 230, 226);
    Hull h = {4.6f, 1.95f, 0.42f, 0.42f, 0.02f, rgb(42, 74, 112), rgb(244, 244, 240), rgb(42, 74, 112), rgb(120, 56, 52), rgb(184, 154, 116), false};
    wb_hull(&h);
    // cabin with rounded edges and dark ports
    wb_box(v3(0, 0.62f, -0.35f), v3(0.95f, 0.42f, 1.35f), 0, rgb(244, 244, 240));
    for (int sd = -1; sd <= 1; sd += 2)
        for (int k = 0; k < 2; k++) wb_box(v3(sd * 0.48f, 0.66f, -0.65f + k * 0.55f), v3(0.02f, 0.1f, 0.28f), 0, rgb(56, 70, 84));
    wb_pole(v3(0, 0.3f, 0.5f), v3(0, 6.2f, 0.5f), 0.06f, 0.045f, 6, mast, mast, true);
    wb_pole(v3(0, 1.2f, 0.5f), v3(0, 1.2f, -2.0f), 0.05f, 0.05f, 6, mast, mast, true);
    // furled sail along the boom under its cover
    wb_pole(v3(0, 1.3f, 0.45f), v3(0, 1.3f, -1.9f), 0.13f, 0.08f, 6, rgb(238, 236, 228), rgb(238, 236, 228), true);
    wb_pole(v3(0, 1.34f, 0.3f), v3(0, 1.34f, -1.7f), 0.15f, 0.1f, 6, rgb(42, 74, 112), rgb(42, 74, 112), true);
}
void wb_build_rowboat(void) {
    Hull h = {2.7f, 1.2f, 0.2f, 0.34f, 0.04f, rgb(150, 112, 80), rgb(236, 232, 224), rgb(176, 72, 60), rgb(176, 72, 60), rgb(164, 128, 92), true};
    wb_hull(&h);
    GXColor wood = rgb(164, 128, 92);
    wb_box(v3(0, 0.24f, 0.15f), v3(0.95f, 0.05f, 0.26f), 0, wood);
    wb_box(v3(0, 0.24f, -0.7f), v3(0.9f, 0.05f, 0.26f), 0, wood);
}
void wb_build_motorboat(void) {
    GXColor glass = rgb(80, 100, 118);
    Hull h = {4.0f, 1.75f, 0.38f, 0.55f, 0.04f, rgb(176, 72, 60), rgb(240, 240, 236), rgb(176, 72, 60), rgb(52, 60, 74), rgb(184, 156, 120), false};
    wb_hull(&h);
    Mtx m;
    wb_box(v3(0, 0.88f, -0.25f), v3(1.25f, 0.62f, 1.35f), 0, rgb(240, 240, 236));
    mtx_trs_local(m, v3(0, 1.08f, 0.5f), v3(-0.45f, 0, 0), v3(1.15f, 0.42f, 0.05f));
    mb_box(m, glass);
    wb_box(v3(0, 1.3f, -0.35f), v3(1.4f, 0.07f, 1.7f), 0, rgb(58, 96, 140));
}
