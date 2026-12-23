// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// bumper bay 3d: the pontoon, tubes, hazards, lane rope, spectator boats and the camera
#include "bumper.h"
#include "../../core/crowd.h"
#include "../../core/fx.h"
#include "../../core/hud.h"
#include "../../core/mem.h"
#include "../../core/world.h"

#include <stdlib.h>

#define TUBE_RAD 0.54f       // the tube lies on the deck: centre line radius and thickness
#define TUBE_THK 0.21f
#define TUBE_Y   0.2f
#define HANDLE_X 0.48f
#define SEAT_Y   0.29f       // hips of the rider, sunk into the hole
#define SEAT_Z   (-0.09f)
#define RECLINE  0.42f       // leaning back so the heels rest on the front of the tube
#define CHARGE_SEGS 24
#define PANEL_GAP 0.032f     // half the gap between two deck panels
#define PANEL_RIM 0.11f      // trim board round each panel

static Mesh *m_top[BB_RINGS][BB_MAX_SECT], *m_side[BB_RINGS][BB_MAX_SECT], *m_ring_top[BB_RINGS], *m_ring_side[BB_RINGS];
static Mesh *m_decal, *m_flag, *m_tube[MAX_PLAYERS], *m_tube_far, *m_ball, *m_lane, *m_boat;
static Mesh *m_arc[CHARGE_SEGS + 1], *m_annulus, *m_arrow, *m_blob, *m_ping;
static Mesh *m_foam_rim, *m_foam[BB_RINGS], *m_foam_end[BB_RINGS][2], *m_foam_tube, *m_foam_patch, *m_crown, *m_wave, *m_wave_foam;
static Texture s_deck_tex, s_grain_tex, s_foam_tex, s_water_tex;
static Mtx s_raft;

// ---------------------------------------------------------------- palette

static const GXColor TEAK_DK = {120, 92, 66, 255};
static const GXColor SEAM = {62, 48, 38, 255};
static const GXColor BEAM = {140, 108, 78, 255};
static const GXColor FLOAT_HI = {236, 238, 240, 255};
static const GXColor FLOAT_LO = {52, 84, 100, 255};
static const GXColor RUBBER = {46, 50, 56, 255};
static const GXColor ACCENT = {41, 182, 236, 255};
static const GXColor NAVY = {28, 44, 78, 255};

// ---------------------------------------------------------------- mesh helpers

static V3 polar(float r, float a, float y) { return v3(r * cosf(a), y, r * sinf(a)); }

static void quad4(V3 a, V3 b, V3 c, V3 d, V3 n, GXColor ca, GXColor cb, GXColor cc, GXColor cd) {
    u16 i0 = mb_vert(a, n, ca), i1 = mb_vert(b, n, cb), i2 = mb_vert(c, n, cc), i3 = mb_vert(d, n, cd);
    mb_quad(i0, i1, i2, i3);
}

static void band_top(float r0, float r1, float a0, float a1, float y, int segs, GXColor c) {
    for (int i = 0; i < segs; i++) {
        float p0 = a0 + (a1 - a0) * i / segs, p1 = a0 + (a1 - a0) * (i + 1) / segs;
        quad4(polar(r0, p0, y), polar(r0, p1, y), polar(r1, p1, y), polar(r1, p0, y), v3(0, 1, 0), c, c, c, c);
    }
}

static void band_wall(float r, float a0, float a1, float y0, float y1, int segs, bool outward, GXColor top, GXColor bot) {
    for (int i = 0; i < segs; i++) {
        float p0 = a0 + (a1 - a0) * i / segs, p1 = a0 + (a1 - a0) * (i + 1) / segs;
        float pm = 0.5f * (p0 + p1);
        V3 n = v3(cosf(pm), 0, sinf(pm));
        if (outward) quad4(polar(r, p0, y1), polar(r, p1, y1), polar(r, p1, y0), polar(r, p0, y0), n, top, top, bot, bot);
        else quad4(polar(r, p1, y1), polar(r, p0, y1), polar(r, p0, y0), polar(r, p1, y0), v3_scale(n, -1), top, top, bot, bot);
    }
}

static void end_wall(float r0, float r1, float a, float y0, float y1, bool end1, GXColor top, GXColor bot) {
    V3 tn = v3(-sinf(a), 0, cosf(a));
    if (end1) quad4(polar(r1, a, y1), polar(r0, a, y1), polar(r0, a, y0), polar(r1, a, y0), tn, top, top, bot, bot);
    else quad4(polar(r0, a, y1), polar(r1, a, y1), polar(r1, a, y0), polar(r0, a, y0), v3_scale(tn, -1), top, top, bot, bot);
}

// the whole stack of a sector edge: deck plate, a teak beam, then the white float into the sea
static void edge_stack(int kind, float r, float r0, float r1, float a0, float a1, float a, int segs, bool outward, bool end1) {
    const float plate = BB_DECK_Y - 0.06f, beam = BB_DECK_Y - 0.2f, bottom = -0.75f;
    if (kind == 0) {
        band_wall(r, a0, a1, plate, BB_DECK_Y, segs, outward, TEAK_DK, TEAK_DK);
        band_wall(r, a0, a1, beam, plate, segs, outward, BEAM, BEAM);
        band_wall(r, a0, a1, bottom, beam, segs, outward, FLOAT_HI, FLOAT_LO);
    } else {
        end_wall(r0, r1, a, plate, BB_DECK_Y, end1, TEAK_DK, TEAK_DK);
        end_wall(r0, r1, a, beam, plate, end1, BEAM, BEAM);
        end_wall(r0, r1, a, bottom, beam, end1, FLOAT_HI, FLOAT_LO);
    }
}

// ---------------------------------------------------------------- deck texture

static float hash2(int x, int y) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return ((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}

// smooth value noise that repeats every `period` cells along x
static float tile_noise(float x, float y, int period) {
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float fx = x - xi, fy = y - yi;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    int x0 = xi % period, x1 = (xi + 1) % period;
    return lerpf(lerpf(hash2(x0, yi + 71), hash2(x1, yi + 71), fx), lerpf(hash2(x0, yi + 72), hash2(x1, yi + 72), fx), fy);
}

// teak decking: 8 boards per tile with their own tone, soft grain, butt joints and fasteners
static void build_deck_texture(void) {
    const int S = 128, BOARDS = 8, BH = S / BOARDS;
    u8* px = pi_alloc(S * S * 4, 32, "bumper deck texels");
    for (int y = 0; y < S; y++) {
        int b = y / BH, yy = y % BH;
        float tone = 0.92f + 0.14f * hash2(b, 7);
        float warm = hash2(b, 11);
        int joint = (int)(hash2(b, 3) * S);
        for (int x = 0; x < S; x++) {
            float g = 0.5f * sinf(x * 0.11f + hash2(b, 1) * 6 + 1.8f * sinf(x * 0.023f + b * 1.3f)) + 0.5f * hash2(x / 4, y);
            float grain = 0.95f + 0.05f * g;
            float r = lerpf(222, 206, warm) * tone * grain, gg = lerpf(190, 178, warm) * tone * grain, bl = lerpf(146, 150, warm) * tone * grain;
            // board edges catch a little less light, like a real eased edge
            float edge = 1 - smoothstep(0.5f, 2.5f, (float)yy) * smoothstep(0.5f, 2.5f, (float)(BH - 1 - yy));
            r *= 1 - 0.18f * edge; gg *= 1 - 0.18f * edge; bl *= 1 - 0.18f * edge;
            int dj = abs(x - joint);
            bool nail = (yy == 4 || yy == BH - 5) && (dj == 3 || abs(x - (joint + S / 2) % S) == 0);
            if (yy == 0) { r = 118; gg = 96; bl = 74; }
            else if (dj == 0) { r *= 0.7f; gg *= 0.7f; bl *= 0.7f; }
            else if (nail) { r = 140; gg = 128; bl = 116; }
            u8* p = px + (y * S + x) * 4;
            p[0] = (u8)clampf(r, 0, 255);
            p[1] = (u8)clampf(gg, 0, 255);
            p[2] = (u8)clampf(bl, 0, 255);
            p[3] = 255;
        }
    }
    tex_create(&s_deck_tex, S, S, px, GX_TF_RGB565, true, true);
    // fine streaky grain, mid-grey neutral, repeats faster than the boards
    const int G = 64;
    for (int y = 0; y < G; y++)
        for (int x = 0; x < G; x++) {
            float n = 0.6f * hash2(x / 6, y) + 0.4f * hash2(x / 2, y / 2);
            float v = 128 + (n - 0.5f) * 34;
            u8* p = px + (y * G + x) * 4;
            p[0] = p[1] = p[2] = 255;
            p[3] = (u8)clampf(v, 0, 255);
        }
    tex_create(&s_grain_tex, G, G, px, GX_TF_I8, true, true);
    // foam: a solid lip at the wall breaking up into lace further out. u runs along the wall, v away from it
    for (int y = 0; y < G; y++)
        for (int x = 0; x < S; x++) {
            float v = (y + 0.5f) / G, n = 0.55f * tile_noise(x / 16.0f, y / 12.0f, S / 16) + 0.45f * tile_noise(x / 7.11f, y / 6.0f, 18);
            float lace = 1 - smoothstep(0.02f, 0.16f, fabsf(n - 0.5f)), body = smoothstep(0.42f, 0.7f, n + 0.35f - v * 0.75f);
            float a = maxf(1 - smoothstep(0.04f, 0.2f, v), maxf(lace * 0.75f, body * 0.6f)) * (1 - smoothstep(0.45f, 1.0f, v)) * smoothstep(0, 0.04f, v);
            u8* p = px + (y * S + x) * 4;
            p[0] = p[1] = p[2] = 255;
            p[3] = (u8)(saturate(a) * 255);
        }
    tex_create(&s_foam_tex, S, G, px, GX_TF_IA8, true, true);
    // the face of a wave: streaks drawn up it, u along the crest and v up the face
    for (int y = 0; y < G; y++)
        for (int x = 0; x < G; x++) {
            float n = 0.6f * tile_noise(x / 4.0f, y / 32.0f, G / 4) + 0.4f * tile_noise(x / 1.6f, y / 21.3f, 40);
            u8* p = px + (y * G + x) * 4;
            p[0] = p[1] = p[2] = (u8)clampf(255 - 110 * (1 - n), 0, 255);
            p[3] = 255;
        }
    tex_create(&s_water_tex, G, G, px, GX_TF_RGB565, true, true);
    pi_free(px);
}

// ---------------------------------------------------------------- meshes

#define DECK_UV 0.5f   // texture tiles per unit

// boards run left to right on screen, straight across every panel
static float deck_u(V3 p) { return v3_dot(p, bb.right) * DECK_UV; }
static float deck_v(V3 p) { return v3_dot(p, bb.fwd) * DECK_UV; }

static void deck_quad(V3 a, V3 b, V3 c, V3 d, GXColor col) {
    V3 up = v3(0, 1, 0);
    u16 i0 = mb_vert_uv(a, up, col, deck_u(a), deck_v(a)), i1 = mb_vert_uv(b, up, col, deck_u(b), deck_v(b));
    u16 i2 = mb_vert_uv(c, up, col, deck_u(c), deck_v(c)), i3 = mb_vert_uv(d, up, col, deck_u(d), deck_v(d));
    mb_quad(i0, i1, i2, i3);
}

// one trim board between an outer and an inner side, textured from a single board; flip keeps it facing up
static void trim_board(V3 o0, V3 o1, V3 i1, V3 i0, float u0, float u1, bool flip, GXColor col) {
    const float vo = 0.02f, vi = 0.105f;
    V3 up = v3(0, 1, 0);
    u16 a = mb_vert_uv(o0, up, col, u0, vo), b = mb_vert_uv(o1, up, col, u1, vo), c = mb_vert_uv(i1, up, col, u1, vi), d = mb_vert_uv(i0, up, col, u0, vi);
    if (flip) mb_quad(a, d, c, b);
    else mb_quad(a, b, c, d);
}

// a panel: boards inside a frame of trim, a shade of its own, and a gap to its neighbours
static void emit_top(int k, int s) {
    const BbRing* r = &bb.ring[k];
    const float y = BB_DECK_Y;
    float tone = 0.94f + 0.06f * hash2(k * 31 + s, 5);
    GXColor field = color_scale(WHITE, tone), trim = color_scale(rgb(202, 180, 158), tone);
    if (k == 0) {
        int segs = 28;
        float R = r->r1 - PANEL_GAP, Rf = R - PANEL_RIM;
        u16 c = mb_vert_uv(v3(0, y, 0), v3(0, 1, 0), field, 0.001f, 0.001f);
        for (int i = 0; i <= segs; i++) {
            V3 p = polar(Rf, TAU_F * i / segs, y);
            mb_vert_uv(p, v3(0, 1, 0), field, deck_u(p), deck_v(p));
        }
        for (int i = 0; i < segs; i++) mb_tri(c, c + 2 + i, c + 1 + i);
        for (int i = 0; i < segs; i++) {
            float p0 = TAU_F * i / segs, p1 = TAU_F * (i + 1) / segs;
            trim_board(polar(R, p0, y), polar(R, p1, y), polar(Rf, p1, y), polar(Rf, p0, y), p0 * R * DECK_UV, p1 * R * DECK_UV, true, trim);
        }
        return;
    }
    float half = PI_F / r->n, phi = bb_sector_angle(k, s);
    float r0 = r->r0 + PANEL_GAP, r1 = r->r1 - (k == BB_RINGS - 1 ? 0.0f : PANEL_GAP), f0 = r0 + PANEL_RIM, f1 = r1 - PANEL_RIM;
    int segs = clampi((int)(2 * half * r1 / 0.45f), 2, 10);
#define EDGE(rad, inset, t) (phi + (half - (PANEL_GAP + (inset)) / (rad)) * (2 * (t) - 1))
    for (int i = 0; i < segs; i++) {
        float t0 = (float)i / segs, t1 = (float)(i + 1) / segs;
        V3 a0 = polar(r0, EDGE(r0, 0, t0), y), a1 = polar(r0, EDGE(r0, 0, t1), y), b0 = polar(f0, EDGE(f0, PANEL_RIM, t0), y), b1 = polar(f0, EDGE(f0, PANEL_RIM, t1), y);
        V3 c0 = polar(f1, EDGE(f1, PANEL_RIM, t0), y), c1 = polar(f1, EDGE(f1, PANEL_RIM, t1), y), d0 = polar(r1, EDGE(r1, 0, t0), y), d1 = polar(r1, EDGE(r1, 0, t1), y);
        float u0 = t0 * 2 * half * r1 * DECK_UV, u1 = t1 * 2 * half * r1 * DECK_UV;
        trim_board(a0, a1, b1, b0, u0, u1, false, trim);
        deck_quad(b0, b1, c1, c0, field);
        trim_board(d0, d1, c1, c0, u0, u1, true, trim);
        if (i == 0) trim_board(a0, d0, c0, b0, 0, (r1 - r0) * DECK_UV, true, trim);
        if (i == segs - 1) trim_board(a1, d1, c1, b1, 0, (r1 - r0) * DECK_UV, false, trim);
    }
#undef EDGE
}

static void emit_side(int k, int s) {
    const BbRing* r = &bb.ring[k];
    const float plate = BB_DECK_Y - 0.06f;
    if (k == 0) {
        band_top(0, r->r1, 0, TAU_F, plate, 24, SEAM);
        edge_stack(0, r->r1, 0, 0, 0, TAU_F, 0, 24, true, false);
        return;
    }
    float half = PI_F / r->n, phi = bb_sector_angle(k, s);
    float a0 = phi - half, a1 = phi + half;
    int segs = clampi((int)(2 * half * r->r1 / 0.45f), 2, 10);
    band_top(r->r0, r->r1, a0, a1, plate, segs, SEAM);
    edge_stack(0, r->r1, 0, 0, a0, a1, 0, segs, true, false);
    edge_stack(0, r->r0 + 0.001f, 0, 0, a0, a1, 0, segs, false, false);
    edge_stack(1, 0, r->r0, r->r1, 0, 0, a1, 0, false, true);
    edge_stack(1, 0, r->r0, r->r1, 0, 0, a0, 0, false, false);
    if (k == BB_RINGS - 1) {
        // d-profile rubber fender running round the outside
        const float R = r->r1 + 0.02f, rr = 0.11f, yc = BB_DECK_Y - 0.13f;
        int around = 6;
        for (int i = 0; i < segs * 2; i++) {
            float p0 = a0 + (a1 - a0) * i / (segs * 2), p1 = a0 + (a1 - a0) * (i + 1) / (segs * 2);
            for (int q = 0; q < around; q++) {
                float b0 = -PI_F * 0.5f + PI_F * q / around, b1 = -PI_F * 0.5f + PI_F * (q + 1) / around;
                V3 n00 = v3(cosf(p0) * cosf(b0), sinf(b0), sinf(p0) * cosf(b0)), n01 = v3(cosf(p0) * cosf(b1), sinf(b1), sinf(p0) * cosf(b1));
                V3 n10 = v3(cosf(p1) * cosf(b0), sinf(b0), sinf(p1) * cosf(b0)), n11 = v3(cosf(p1) * cosf(b1), sinf(b1), sinf(p1) * cosf(b1));
                V3 c0 = polar(R, p0, yc), c1 = polar(R, p1, yc);
                u16 i0 = mb_vert(v3_add(c0, v3_scale(n00, rr)), n00, RUBBER), i1 = mb_vert(v3_add(c1, v3_scale(n10, rr)), n10, RUBBER);
                u16 i2 = mb_vert(v3_add(c1, v3_scale(n11, rr)), n11, RUBBER), i3 = mb_vert(v3_add(c0, v3_scale(n01, rr)), n01, RUBBER);
                mb_quad(i0, i3, i2, i1);
            }
        }
    }
    }

static Mesh* build_top(int k, int s) { mb_begin(0); emit_top(k, s); return mb_end(); }
static Mesh* build_side(int k, int s) { mb_begin(0); emit_side(k, s); return mb_end(); }

// a whole ring in one mesh: drawn while none of its panels is moving, which is most of a round
static Mesh* build_ring_top(int k) { mb_begin(0); for (int s = 0; s < bb.ring[k].n; s++) emit_top(k, s); return mb_end(); }
static Mesh* build_ring_side(int k) { mb_begin(0); for (int s = 0; s < bb.ring[k].n; s++) emit_side(k, s); return mb_end(); }

// painted center mark: a crisp ring and the venue disc
static Mesh* build_decal(void) {
    mb_begin(0);
    float y = BB_DECK_Y + 0.006f;
    band_top(0.92f, 1.0f, 0, TAU_F, y, 40, rgb(244, 244, 240));
    band_top(0.0f, 0.42f, 0, TAU_F, y, 32, ACCENT);
    band_top(0.42f, 0.48f, 0, TAU_F, y + 0.002f, 32, rgb(244, 244, 240));
    band_top(0.16f, 0.2f, 0, TAU_F, y + 0.002f, 24, rgb(244, 244, 240));
    return mb_end();
}

static Mesh* build_flag(void) {
    mb_begin(0);
    Mtx m;
    mtx_trs(m, v3(0, 0, 0), 0, v3(0.03f, 1.5f, 0.03f));
    mb_cylinder(m, 8, false, rgb(214, 220, 226));
    mtx_trs(m, v3(0, 1.5f, 0), 0, v3(0.05f, 0.05f, 0.05f));
    mb_sphere(m, 8, 5, rgb(214, 220, 226));
    // swallowtail racing flag, both sides
    V3 p[5] = {{0, 1.46f, 0}, {0, 1.08f, 0}, {0.58f, 1.08f, 0}, {0.44f, 1.27f, 0}, {0.58f, 1.46f, 0}};
    for (int side = 0; side < 2; side++) {
        V3 n = v3(0, 0, side ? -1.0f : 1.0f);
        u16 b = mb_count();
        for (int k = 0; k < 5; k++) mb_vert(p[k], n, WHITE);
        if (!side) { mb_tri(b, b + 1, b + 3); mb_tri(b + 1, b + 2, b + 3); mb_tri(b, b + 3, b + 4); }
        else { mb_tri(b, b + 3, b + 1); mb_tri(b + 1, b + 3, b + 2); mb_tri(b, b + 4, b + 3); }
    }
    return mb_end();
}

// bumper tube: glossy vinyl in the player colour, white panels fore and aft, a rubbing strip and two straps
static Mesh* build_tube(GXColor col) {
    mb_begin(0);
    const int U = 32, V = 12;
    u16 base = mb_count();
    for (int i = 0; i <= U; i++)
        for (int j = 0; j <= V; j++) {
            float a = TAU_F * i / U, b = TAU_F * j / V;
            V3 n = v3(cosf(a) * cosf(b), sinf(b), sinf(a) * cosf(b));
            V3 p = v3(cosf(a) * TUBE_RAD + n.x * TUBE_THK, n.y * TUBE_THK, sinf(a) * TUBE_RAD + n.z * TUBE_THK);
            bool panel = i % 16 == 7 || i % 16 == 8 || i % 16 == 9;   // centred on +z and -z
            mb_vert(p, n, panel ? rgb(246, 247, 248) : color_scale(col, 0.82f + 0.18f * smoothstep(-0.9f, 0.1f, n.y)));
        }
    for (int i = 0; i < U; i++)
        for (int j = 0; j < V; j++) {
            u16 a = base + i * (V + 1) + j, b = a + V + 1;
            mb_quad(a, a + 1, b + 1, b);
        }
    Mtx m;
    mtx_trs(m, v3(0, 0, 0), 0, v3(1, 0.9f, 1));
    mb_torus(m, TUBE_RAD + TUBE_THK - 0.005f, 0.05f, 32, 5, rgb(36, 38, 44));
    for (int h = 0; h < 2; h++) {
        mtx_trs_local(m, v3(h ? HANDLE_X : -HANDLE_X, TUBE_THK - 0.03f, 0.02f), v3(0, 0, PI_F * 0.5f), v3(1, 1, 1.25f));
        mb_torus(m, 0.075f, 0.02f, 12, 5, rgb(36, 38, 44));
    }
    return mb_end();
}

static Mesh* build_ball(void) {
    static const u32 gore[6] = {0xf4f4f0, 0x29b6ec, 0xf4f4f0, 0x1c2c4e, 0xf4f4f0, 0xffc629};
    mb_begin(0);
    const int sv = 12, per = 5;
    for (int g = 0; g < 6; g++) {
        GXColor c = hexc(gore[g]);
        u16 base = mb_count();
        for (int j = 0; j <= sv; j++) {
            float th = PI_F * j / sv;
            for (int i = 0; i <= per; i++) {
                float ph = TAU_F * (g + (float)i / per) / 6;
                V3 n = v3(sinf(th) * sinf(ph), cosf(th), sinf(th) * cosf(ph));
                mb_vert(n, n, c);
            }
        }
        for (int j = 0; j < sv; j++)
            for (int i = 0; i < per; i++) {
                u16 a = base + j * (per + 1) + i, b = a + per + 1;
                if (j != 0) mb_tri(a, b, a + 1);
                if (j != sv - 1) mb_tri(a + 1, b, b + 1);
            }
    }
    return mb_end();
}

// a lane float: a fat bead with rounded shoulders, threaded on the rope along the tangent at angle a
static void lane_float(float a, GXColor c) {
    static const float X[4] = {-0.19f, -0.11f, 0.11f, 0.19f}, R[4] = {0.07f, 0.18f, 0.18f, 0.07f}, NX[4] = {-0.8f, -0.35f, 0.35f, 0.8f};
    const int SEG = 8;
    V3 at = polar(BB_LANE_R, a, 0.02f), tan = v3(-sinf(a), 0, cosf(a)), out = v3(cosf(a), 0, sinf(a));
    u16 base = mb_count();
    for (int i = 0; i < 4; i++)
        for (int j = 0; j <= SEG; j++) {
            float t = TAU_F * j / SEG;
            V3 rad = v3_add(v3_scale(out, cosf(t)), v3(0, sinf(t), 0));
            mb_vert(v3_add(at, v3_add(v3_scale(tan, X[i]), v3_scale(rad, R[i]))), v3_norm(v3_add(rad, v3_scale(tan, NX[i]))), c);
        }
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < SEG; j++) {
            u16 p = base + i * (SEG + 1) + j, q = p + SEG + 1;
            mb_quad(p, p + 1, q + 1, q);
        }
}

// circular lane line of floats that marks the arena, one mesh. the buoys hang in gaps of their own
static Mesh* build_lane(void) {
    mb_begin(0);
    const int N = 76;
    mb_torus(NULL, BB_LANE_R, 0.022f, 76, 4, rgb(230, 230, 224));
    for (int i = 0; i < N; i++) {
        int q = i % 19;
        float a = TAU_F * (i + 0.5f) / N + PI_F * 0.25f;
        if (q == 0 || q == 18) continue;   // either side of a buoy
        lane_float(a, q > 6 && q < 12 ? ACCENT : ((q + 2) / 3) % 2 ? rgb(244, 244, 240) : rgb(220, 56, 52));
    }
    return mb_end();
}

// flat ring from r0 to r1 over angles a0..a1 whose edges fade out, so it stays smooth at any size
static void soft_band(float r0, float r1, float a0, float a1, int segs) {
    const float f = 0.035f, R[4] = {r0 - f, r0 + f, r1 - f, r1 + f};
    GXColor in = WHITE, out = rgba(255, 255, 255, 0);
    for (int i = 0; i < segs; i++) {
        float p0 = a0 + (a1 - a0) * i / segs, p1 = a0 + (a1 - a0) * (i + 1) / segs;
        for (int b = 0; b < 3; b++) {
            GXColor ca = b == 0 ? out : in, cb = b == 2 ? out : in;
            quad4(polar(R[b], p0, 0), polar(R[b], p1, 0), polar(R[b + 1], p1, 0), polar(R[b + 1], p0, 0), v3(0, 1, 0), ca, ca, cb, cb);
        }
    }
}

// charge gauge filled to k of CHARGE_SEGS steps, one mesh per level so a gauge is one draw
static Mesh* build_arc(int k) {
    mb_begin(0);
    soft_band(0.86f, 1.0f, 0, TAU_F * k / CHARGE_SEGS, k * 2);
    return mb_end();
}

static Mesh* build_annulus(float r0, float r1) {
    mb_begin(0);
    soft_band(r0, r1, 0, TAU_F, 48);
    return mb_end();
}

static Mesh* build_blob(void) {
    mb_begin(0);
    int segs = 24;
    V3 up = v3(0, 1, 0);
    u16 c = mb_vert(v3(0, 0, 0), up, WHITE);
    u16 base = mb_count();
    for (int i = 0; i <= segs; i++) mb_vert(polar(0.62f, TAU_F * i / segs, 0), up, rgba(255, 255, 255, 215));
    u16 rim = mb_count();
    for (int i = 0; i <= segs; i++) mb_vert(polar(1.0f, TAU_F * i / segs, 0), up, rgba(255, 255, 255, 0));
    for (int i = 0; i < segs; i++) {
        mb_tri(c, base + i + 1, base + i);
        mb_quad(base + i, base + i + 1, rim + i + 1, rim + i);
    }
    return mb_end();
}

static Mesh* build_arrow(void) {
    mb_begin(0);
    V3 up = v3(0, 1, 0);
    GXColor c = WHITE;
    u16 a = mb_vert(v3(-0.1f, 0, 0), up, rgba(255, 255, 255, 40)), b = mb_vert(v3(0.1f, 0, 0), up, rgba(255, 255, 255, 40));
    u16 cc = mb_vert(v3(0.1f, 0, 0.7f), up, c), d = mb_vert(v3(-0.1f, 0, 0.7f), up, c);
    mb_quad(a, d, cc, b);
    u16 h0 = mb_vert(v3(-0.28f, 0, 0.64f), up, c), h1 = mb_vert(v3(0.28f, 0, 0.64f), up, c), h2 = mb_vert(v3(0, 0, 1.0f), up, c);
    mb_tri(h0, h2, h1);
    return mb_end();
}

// a widening ring with a soft wake inside it
static Mesh* build_ping(void) {
    static const float R[3] = {0.8f, 0.94f, 1.0f};
    mb_begin(0);
    for (int b = 0; b < 2; b++) {
        GXColor c0 = rgba(255, 255, 255, b ? 255 : 0), c1 = rgba(255, 255, 255, b ? 0 : 255);
        for (int i = 0; i < 48; i++) {
            float p0 = TAU_F * i / 48, p1 = TAU_F * (i + 1) / 48;
            quad4(polar(R[b], p0, 0), polar(R[b], p1, 0), polar(R[b + 1], p1, 0), polar(R[b + 1], p0, 0), v3(0, 1, 0), c0, c0, c1, c1);
        }
    }
    return mb_end();
}

#define FOAM_RIM  0.8f     // how far foam reaches from the rim of the raft
#define FOAM_HOLE 0.5f     // and into a hole in the deck
#define FOAM_IN   0.12f    // it starts that far under the planks
#define FOAM_TILE 3.2f     // units of edge per texture repeat

// one more step along a foam edge: a point on the wall and how far the foam reaches from it, joined to the step before
static void foam_step(V3 wall, V3 out, float u, bool join) {
    V3 up = v3(0, 1, 0);
    u16 i = mb_vert_uv(v3_sub(wall, v3_scale(v3_norm(out), FOAM_IN)), up, WHITE, u, 0), j = mb_vert_uv(v3_add(wall, out), up, WHITE, u, 1);
    if (join) mb_quad(i - 2, j - 2, j, i);
}

static void foam_arc(float r, float w, float a0, float a1, int segs, float u0, float u1) {
    for (int i = 0; i <= segs; i++) {
        float t = (float)i / segs, a = lerpf(a0, a1, t);
        foam_step(polar(r, a, 0), polar(w, a, 0), lerpf(u0, u1, t), i > 0);
    }
}

// round a corner in two flat pieces: a fan would pinch the lace into a white shard
static void foam_corner(V3 at, V3 from, V3 to, float u0, float u1) {
    V3 up = v3(0, 1, 0), mid = v3_add(at, v3_scale(v3_add(from, to), 0.75f));
    float lf = v3_len(from), lt = v3_len(to), vf = FOAM_IN / (FOAM_IN + lf), vt = FOAM_IN / (FOAM_IN + lt);
    u16 a = mb_vert_uv(at, up, WHITE, u0, vf), b = mb_vert_uv(v3_add(at, from), up, WHITE, u0, 1);
    u16 c = mb_vert_uv(mid, up, WHITE, lerpf(u0, u1, lt / (lf + lt)), 1);
    u16 d = mb_vert_uv(at, up, WHITE, u1, vt), e = mb_vert_uv(v3_add(at, to), up, WHITE, u1, 1);
    mb_tri(a, b, c);
    mb_tri(d, c, e);
}

static Mesh* build_foam_ring(float r, float w, int segs, float tiles) {
    mb_begin(0);
    foam_arc(r, w, 0, TAU_F, segs, 0, tiles);
    return mb_end();
}

// what a splash leaves behind: a ring of foam that thins out both ways, a unit across
static Mesh* build_foam_patch(void) {
    enum { N = 28 };
    static const float R[4] = {0.16f, 0.4f, 0.62f, 1.0f}, V[4] = {0.5f, 0.3f, 0.42f, 1.0f};
    static const u8 A[4] = {0, 190, 255, 255};
    mb_begin(0);
    for (int i = 0; i <= N; i++)
        for (int j = 0; j < 4; j++) mb_vert_uv(polar(R[j], TAU_F * i / N, 0), v3(0, 1, 0), rgba(255, 255, 255, A[j]), 2.0f * i / N, V[j]);
    for (int i = 0; i < N; i++)
        for (int j = 0; j < 3; j++) {
            u16 q = i * 4 + j;
            mb_quad(q, q + 1, q + 5, q + 4);
        }
    return mb_end();
}

// foam round one panel of ring k, +x out from the middle: both arcs, or the side at end = 1 or -1 with its corners
static Mesh* build_foam_panel(int k, int end) {
    const BbRing* r = &bb.ring[k];
    const bool rim = k == BB_RINGS - 1;
    float h = PI_F / r->n, r0 = r->r0, r1 = r->r1 + (rim ? 0.1f : 0), w = FOAM_HOLE, w1 = rim ? FOAM_RIM : w;
    // whole repeats along both arcs and over the rest of the way round, so the lace has no seam
    float n1 = maxf(1, floorf(2 * h * r1 / FOAM_TILE + 0.5f)), n0 = maxf(1, floorf(2 * h * r0 / FOAM_TILE + 0.5f));
    float side = (r1 - r0) / FOAM_TILE, cap = (ceilf(2 * side + 0.8f) - 2 * side) * 0.25f;
    mb_begin(0);
    if (!end) {
        int segs = clampi((int)(2 * h * r1 / 0.45f), 3, 10);
        float u = n1 + side + 2 * cap;
        foam_arc(r1, w1, -h, h, segs, 0, n1);
        foam_arc(r0, -w, h, -h, segs, u, u + n0);
    } else {
        float a = end * h, u = end > 0 ? n1 : 0;
        V3 out = v3(-sinf(h) * w, 0, end * cosf(h) * w);
        side *= end, cap *= end;
        foam_corner(polar(r1, a, 0), polar(w1, a, 0), out, u, u + cap); u += cap;
        foam_step(polar(r1, a, 0), out, u, false); u += side;
        foam_step(polar(r0, a, 0), out, u, true);
        foam_corner(polar(r0, a, 0), out, polar(-w, a, 0), u, u + cap);
    }
    return mb_end();
}

// spray thrown up round whatever fell in: a wall flaring outwards from the water into a ragged rim, a unit across and high
static Mesh* build_crown(void) {
    enum { N = 30 };
    static const float R[4] = {0.86f, 0.92f, 1.08f, 1.36f}, Y[4] = {-0.3f, 0.3f, 0.74f, 1.0f}, V[4] = {0.05f, 0.25f, 0.55f, 0.93f};
    static const u8 L[4] = {214, 228, 244, 255};
    mb_begin(0);
    for (int i = 0; i <= N; i++) {
        float a = TAU_F * i / N, tip = 1 + 0.2f * sinf(a * 5 + 1) + 0.13f * sinf(a * 9 + 4);
        for (int j = 0; j < 4; j++) {
            float y = j ? Y[j] * lerpf(1, tip, Y[j]) : Y[j];
            mb_vert_uv(polar(R[j] * lerpf(1, tip, 0.35f * Y[j]), a, y), v3(cosf(a), 0, sinf(a)), rgb(L[j], (u8)minf(L[j] + 8, 255), 255), 3.0f * i / N, V[j]);
        }
    }
    for (int i = 0; i < N; i++)
        for (int j = 0; j < 3; j++) {
            u16 q = i * 4 + j;
            mb_quad(q, q + 1, q + 5, q + 4);
        }
    return mb_end();
}

// ---- the wave: it runs along +z with its crest along x, WAVE_HALF to either side
#define WAVE_HALF 22.0f
#define WAVE_COLS 44

// how high the wave stands at x along its crest, 0..1: it dies away into the sea at both ends
static float wave_height(float x) {
    return (1 - smoothstep(12.0f, WAVE_HALF, fabsf(x))) * (0.93f + 0.07f * sinf(x * 0.9f + 1) + 0.05f * sinf(x * 2.3f));
}
static float wave_line(float x) { return 0.34f * sinf(x * 0.42f + 0.5f) + 0.15f * sinf(x * 1.13f + 2); }

typedef struct { float z, y, v; u8 r, g, b, a; } WaveRow;

static void wave_sheet(const WaveRow* row, int rows, float tile, float ragged) {
    u16 base = mb_count();
    for (int i = 0; i <= WAVE_COLS; i++) {
        float x = lerpf(-WAVE_HALF, WAVE_HALF, (float)i / WAVE_COLS), h = wave_height(x);
        float reach = 1 + ragged * (sinf(x * 0.77f + 2) + 0.7f * sinf(x * 1.9f));
        for (int j = 0; j < rows; j++) {
            const WaveRow* w = &row[j];
            float y = lerpf(-0.45f, w->y, h);
            mb_vert_uv(v3(x, y, wave_line(x) + w->z * (0.6f + 0.4f * h)), v3(0, 1, 0), rgba(w->r, w->g, w->b, w->a), x / tile,
                       ragged > 0 ? minf(w->v * reach, 0.995f) : w->v);
        }
    }
    for (int i = 0; i < WAVE_COLS; i++)
        for (int j = 0; j < rows - 1; j++) {
            u16 q = base + i * rows + j;
            mb_quad(q, q + rows, q + rows + 1, q + 1);
        }
}

// the water: a steep face that glows where it is thin, a long back that runs out into the sea
static Mesh* build_wave(void) {
    static const WaveRow W[] = {
        {1.70f, -0.40f, 0.0f, 24, 92, 132, 0},   {1.22f, -0.10f, 0.2f, 26, 98, 140, 235}, {0.86f, 0.26f, 0.45f, 32, 118, 160, 250},
        {0.58f, 0.64f, 0.7f, 52, 158, 190, 250}, {0.38f, 0.96f, 0.9f, 104, 206, 216, 252}, {0.20f, 1.16f, 1.05f, 176, 236, 236, 255},
        {-0.06f, 1.22f, 1.2f, 120, 206, 218, 255}, {-0.6f, 1.10f, 1.45f, 74, 176, 206, 252}, {-1.5f, 0.80f, 1.9f, 58, 160, 200, 245},
        {-2.8f, 0.42f, 2.5f, 52, 152, 194, 220}, {-4.3f, 0.10f, 3.2f, 50, 148, 190, 130}, {-5.9f, -0.35f, 4.0f, 48, 146, 188, 0},
    };
    mb_begin(0);
    wave_sheet(W, ARRAY_LEN(W), 2.6f, 0);
    return mb_end();
}

// and its foam: a lip that tumbles down the face, and what it leaves on the back
static Mesh* build_wave_foam(void) {
    static const WaveRow FACE[] = {
        {1.24f, -0.10f, 0.99f, 255, 255, 255, 255}, {0.88f, 0.27f, 0.66f, 255, 255, 255, 255}, {0.60f, 0.66f, 0.42f, 255, 255, 255, 255},
        {0.40f, 0.98f, 0.22f, 255, 255, 255, 255},  {0.21f, 1.18f, 0.08f, 255, 255, 255, 255},
    };
    static const WaveRow BACK[] = {
        {0.21f, 1.18f, 0.08f, 255, 255, 255, 255}, {-0.06f, 1.24f, 0.13f, 255, 255, 255, 255}, {-0.6f, 1.12f, 0.26f, 255, 255, 255, 255},
        {-1.5f, 0.82f, 0.48f, 250, 253, 255, 245}, {-2.8f, 0.44f, 0.74f, 240, 250, 255, 225},  {-4.0f, 0.17f, 0.99f, 235, 248, 255, 200},
    };
    mb_begin(0);
    wave_sheet(FACE, ARRAY_LEN(FACE), FOAM_TILE, 0.12f);
    wave_sheet(BACK, ARRAY_LEN(BACK), FOAM_TILE, 0.12f);
    return mb_end();
}

// an open launch, bow at +x: white hull, navy strake, teak gunwale and sole, two thwarts and an outboard
static Mesh* build_boat(void) {
    enum { N = 12, P = 4 };
    static const float beam[N + 1] = {0.70f, 0.78f, 0.84f, 0.88f, 0.90f, 0.90f, 0.88f, 0.83f, 0.75f, 0.63f, 0.47f, 0.27f, 0.02f};
    GXColor white = rgb(244, 244, 242), teak = rgb(176, 128, 84), inside = rgb(214, 208, 196);
    V3 g[2][N + 1][P];
    for (int s = 0; s < 2; s++)
        for (int i = 0; i <= N; i++) {
            float t = (float)i / N, x = lerpf(-2.0f, 2.3f, t), z = (s ? 1 : -1) * beam[i];
            float sheer = 0.44f + 0.2f * t * t * t, keel = -0.3f + 0.42f * powf(t, 5);
            g[s][i][0] = v3(x, keel, 0);
            g[s][i][1] = v3(x, lerpf(keel, sheer, 0.4f), z * 0.8f);
            g[s][i][2] = v3(x, sheer - 0.11f, z * 0.97f);
            g[s][i][3] = v3(x, sheer, z);
        }
    mb_begin(0);
    for (int s = 0; s < 2; s++)
        for (int i = 0; i < N; i++) {
            float sg = s ? 1.0f : -1.0f;
            for (int q = 0; q < P - 1; q++) {
                V3 a = g[s][i][q], b = g[s][i + 1][q], c = g[s][i + 1][q + 1], d = g[s][i][q + 1];
                V3 n = v3_norm(v3_scale(v3_cross(v3_sub(b, a), v3_sub(d, a)), -sg));
                GXColor col = q == P - 2 ? NAVY : white;
                if (s) quad4(b, a, d, c, n, col, col, col, col);
                else quad4(a, b, c, d, n, col, col, col, col);
            }
            // gunwale, inner side and half of the sole
            V3 o0 = g[s][i][3], o1 = g[s][i + 1][3];
            V3 w0 = v3(o0.x, o0.y, o0.z * 0.88f), w1 = v3(o1.x, o1.y, o1.z * 0.88f), f0 = v3(o0.x, 0.12f, o0.z * 0.78f), f1 = v3(o1.x, 0.12f, o1.z * 0.78f);
            V3 up = v3(0, 1, 0), in = v3(0, 0.2f, -sg), m0 = v3(o0.x, 0.12f, 0), m1 = v3(o1.x, 0.12f, 0);
            if (s) {
                quad4(o0, o1, w1, w0, up, teak, teak, teak, teak);
                quad4(w0, w1, f1, f0, in, inside, inside, inside, inside);
                quad4(f0, f1, m1, m0, up, teak, teak, teak, teak);
            } else {
                quad4(o1, o0, w0, w1, up, teak, teak, teak, teak);
                quad4(w1, w0, f0, f1, in, inside, inside, inside, inside);
                quad4(f1, f0, m0, m1, up, teak, teak, teak, teak);
            }
        }
    V3 tl = g[0][0][3], tr = g[1][0][3];
    quad4(v3(tl.x, tl.y, tl.z), v3(tr.x, tr.y, tr.z), v3(tr.x, -0.28f, tr.z * 0.6f), v3(tl.x, -0.28f, tl.z * 0.6f), v3(-1, 0, 0), white, white, white, white);
    quad4(v3(tr.x + 0.02f, tr.y, tr.z), v3(tl.x + 0.02f, tl.y, tl.z), v3(tl.x + 0.02f, 0.1f, tl.z), v3(tr.x + 0.02f, 0.1f, tr.z), v3(1, 0, 0), inside, inside, inside, inside);
    Mtx m;
    for (int k = 0; k < 2; k++) {
        mtx_trs(m, v3(k ? 0.75f : -0.65f, 0.33f, 0), 0, v3(0.26f, 0.05f, 1.5f));
        mb_box(m, teak);
    }
    mtx_trs(m, v3(-2.12f, 0.5f, 0), 0, v3(1, 1, 1));
    mb_rounded_box(m, v3(0.3f, 0.36f, 0.24f), 0.07f, 2, rgb(52, 58, 68));
    mtx_trs(m, v3(-2.1f, 0.0f, 0), 0, v3(0.1f, 0.7f, 0.07f));
    mb_box(m, rgb(52, 58, 68));
    return mb_end();
}

void bb_draw_init(void) {
    build_deck_texture();
    for (int k = 0; k < BB_RINGS; k++) {
        for (int s = 0; s < bb.ring[k].n; s++) {
            m_top[k][s] = build_top(k, s);
            m_side[k][s] = build_side(k, s);
        }
        m_ring_top[k] = k ? build_ring_top(k) : NULL;
        m_ring_side[k] = k ? build_ring_side(k) : NULL;
        m_foam[k] = k ? build_foam_panel(k, 0) : build_foam_ring(bb.ring[0].r1, FOAM_HOLE, 28, 3);
        for (int e = 0; e < 2; e++) m_foam_end[k][e] = k ? build_foam_panel(k, e ? 1 : -1) : NULL;
    }
    m_decal = build_decal();
    m_foam_rim = build_foam_ring(BB_RAFT_R + 0.1f, FOAM_RIM, 98, bb.ring[BB_RINGS - 1].n);
    m_foam_tube = build_foam_ring(TUBE_RAD + TUBE_THK, 0.4f, 24, 2);
    m_foam_patch = build_foam_patch();
    m_crown = build_crown();
    m_flag = build_flag();
    for (int i = 0; i < MAX_PLAYERS; i++) m_tube[i] = build_tube(PLAYER_COLORS[i]);
    mb_begin(0);
    mb_torus(NULL, TUBE_RAD, TUBE_THK + 0.02f, 24, 6, WHITE);
    m_tube_far = mb_end();
    m_ball = build_ball();
    m_lane = build_lane();
    for (int k = 1; k <= CHARGE_SEGS; k++) m_arc[k] = build_arc(k);
    m_annulus = build_annulus(0.86f, 1.0f);
    m_ping = build_ping();
    m_blob = build_blob();
    m_arrow = build_arrow();
    m_wave = build_wave();
    m_wave_foam = build_wave_foam();
    m_boat = build_boat();
}

void bb_draw_free(void) {
    Mesh** all[] = {&m_decal, &m_flag, &m_tube_far, &m_ball, &m_lane, &m_boat, &m_annulus, &m_ping, &m_blob, &m_arrow,
                    &m_foam_rim, &m_foam_tube, &m_foam_patch, &m_crown, &m_wave, &m_wave_foam};
    for (int i = 0; i < ARRAY_LEN(all); i++) { mesh_free(*all[i]); *all[i] = NULL; }
    for (int k = 0; k < BB_RINGS; k++) {
        for (int s = 0; s < BB_MAX_SECT; s++) {
            mesh_free(m_top[k][s]); mesh_free(m_side[k][s]);
            m_top[k][s] = m_side[k][s] = NULL;
        }
        mesh_free(m_foam[k]);
        for (int e = 0; e < 2; e++) { mesh_free(m_foam_end[k][e]); m_foam_end[k][e] = NULL; }
        mesh_free(m_ring_top[k]);
        mesh_free(m_ring_side[k]);
        m_foam[k] = m_ring_top[k] = m_ring_side[k] = NULL;
    }
    for (int i = 0; i < MAX_PLAYERS; i++) { mesh_free(m_tube[i]); m_tube[i] = NULL; }
    for (int k = 0; k <= CHARGE_SEGS; k++) { mesh_free(m_arc[k]); m_arc[k] = NULL; }
    tex_free(&s_deck_tex);
    tex_free(&s_grain_tex);
    tex_free(&s_foam_tex);
    tex_free(&s_water_tex);
}

// ---------------------------------------------------------------- camera

V3 bb_world(V3 bay) { return v3_add(bb.C, bay); }

static void cam_basis(const Camera* c, V3* f, V3* r, V3* u) {
    *f = v3_norm(v3_sub(c->target, c->eye));
    *r = v3_norm(v3_cross(*f, v3(0, 1, 0)));
    *u = v3_cross(*r, *f);
}

bool bb_project(V3 bay, float* ux, float* uy) {
    const Camera* c = &bb.cam.cam;
    V3 f, r, u;
    cam_basis(c, &f, &r, &u);
    V3 d = v3_sub(bb_world(bay), c->eye);
    float z = v3_dot(d, f);
    if (z < c->znear) return false;
    float t = tanf(c->fovy * PI_F / 360.0f), aspect = UI_W / UI_H;
    float nx = v3_dot(d, r) / (z * t * aspect), ny = v3_dot(d, u) / (z * t);
    *ux = (nx * 0.5f + 0.5f) * UI_W;
    *uy = (0.5f - ny * 0.5f) * UI_H;
    return true;
}

bool bb_pick(float ux, float uy, float plane_y, V3* out) {
    const Camera* c = &bb.cam.cam;
    V3 f, r, u;
    cam_basis(c, &f, &r, &u);
    float t = tanf(c->fovy * PI_F / 360.0f), aspect = UI_W / UI_H;
    float nx = ux / UI_W * 2 - 1, ny = 1 - uy / UI_H * 2;
    V3 dir = v3_norm(v3_add(f, v3_add(v3_scale(r, nx * t * aspect), v3_scale(u, ny * t))));
    if (dir.y > -1e-4f) return false;
    float k = (bb.C.y + plane_y - c->eye.y) / dir.y;
    if (k <= 0) return false;
    V3 hit = v3_add(c->eye, v3_scale(dir, k));
    *out = v3(hit.x - bb.C.x, plane_y, hit.z - bb.C.z);
    return true;
}

void bb_camera_update(float dt, int focus_slot, int mode) {
    BbCam* c = &bb.cam;
    float aspect = UI_W / UI_H;
    const float fovy = 40.0f;
    float tv = tanf(fovy * PI_F / 360.0f), th = tv * aspect;
    V3 focus = v3(0, BB_DECK_Y, 0);
    float dist = 18.5f, pitch = 0.88f, yaw_off = 0;
    if (mode == CAM_PLAY) {
        // everyone still up and most of what is left of the raft, so the danger is always readable
        float keep = 0.85f * bb_outer_radius();
        float minu = -keep, maxu = keep, minv = -keep, maxv = keep;
        for (int i = 0; i < bb.n; i++) {
            BbPlayer* p = &bb.pl[i];
            if (p->state != PS_DECK && !(p->state == PS_FALL && p->fall_t < 0.5f)) continue;
            float u = v3_dot(p->pos, bb.right), v = v3_dot(p->pos, bb.fwd);
            minu = minf(minu, u); maxu = maxf(maxu, u);
            minv = minf(minv, v); maxv = maxf(maxv, v);
        }
        minv -= 1.0f;
        maxv += 0.8f;
        // the near edge of that lands just above the score chips and the furthest heads just under the clock
        const float lo = (HUD_CHIPS_TOP - 10 - UI_H * 0.5f) / (UI_H * 0.5f) * tv, hi = (UI_H * 0.5f - 104) / (UI_H * 0.5f) * tv, head = 1.2f;
        pitch = 0.6f;
        float sp = sinf(pitch), cp = cosf(pitch), L = maxv - minv, k = lo / (sp + lo * cp);
        dist = (L * sp + head * cp - hi * (L * cp - head * sp)) / (k * sp + hi * (1 - k * cp));
        dist = clampf(maxf(dist, (0.5f * (maxu - minu) + 1.6f) / th), 11.5f, 26.0f);
        focus = v3_add(v3_scale(bb.right, 0.4f * (minu + maxu)), v3_scale(bb.fwd, minv + k * dist));
        focus.y = BB_DECK_Y;
        yaw_off = sinf(bb.time * 0.11f) * 0.05f;
    } else if (mode == CAM_WINNER || mode == CAM_VICTORY) {
        BbPlayer* p = &bb.pl[clampi(focus_slot, 0, bb.n - 1)];
        V3 at = p->state == PS_DECK ? p->pos : v3(p->pos.x, 0, p->pos.z);
        // a round winner sits above the result card
        focus = v3(at.x, maxf(at.y, 0) + (mode == CAM_VICTORY ? 0.45f : 0.1f), at.z);
        dist = mode == CAM_VICTORY ? 5.6f : 7.2f;
        pitch = mode == CAM_VICTORY ? 0.3f : 0.48f;
        yaw_off = mode == CAM_VICTORY ? sinf(bb.time * 0.35f) * 0.45f + 0.3f : 0.15f;
    } else if (mode == CAM_INTRO) {
        dist = 24.0f;
        pitch = 0.36f;
        yaw_off = -0.55f + bb.time * 0.04f;
    } else if (mode == CAM_CARD) {
        focus = v3_add(focus, v3_scale(bb.fwd, 2.4f));
        dist = 19.0f;
        pitch = 0.6f;
        yaw_off = 0.35f + 0.1f * sinf(bb.time * 0.5f);
    }
    float rate = mode == CAM_PLAY ? 2.4f : 2.0f;
    if (c->dist <= 0) { c->focus = focus; c->dist = dist; c->pitch = pitch; c->yaw = yaw_off; }
    c->focus = v3_lerp(c->focus, focus, 1 - expf(-rate * dt));
    c->dist = approach(c->dist, dist, rate * 0.8f);
    c->pitch = approach(c->pitch, pitch, rate * 0.8f);
    c->yaw = approach(c->yaw, yaw_off, rate * 0.7f);
    c->shake = maxf(0, c->shake - dt * 1.4f);
    c->punch = maxf(0, c->punch - dt * 2.5f);

    // the hit punch eases in and out instead of snapping
    float pk = (c->punch > 0.7f ? (1 - c->punch) / 0.3f : c->punch / 0.7f) * gfx_sway();
    float d = c->dist * (1 - 0.08f * ease_in_out(pk));
    V3 fo = v3_lerp(c->focus, c->punch_at, 0.15f * ease_in_out(pk));
    V3 back = v3_add(v3_scale(bb.fwd, -cosf(c->yaw)), v3_scale(bb.right, sinf(c->yaw)));
    V3 eye = v3_add(fo, v3_add(v3_scale(back, cosf(c->pitch) * d), v3(0, sinf(c->pitch) * d, 0)));
    float s = c->shake * c->shake * 0.9f * gfx_sway();
    V3 jit = v3(sinf(bb.time * 61) * s, sinf(bb.time * 53 + 1) * s * 0.7f, cosf(bb.time * 57) * s);
    c->cam.eye = bb_world(v3_add(eye, jit));
    c->cam.target = bb_world(v3_add(fo, v3_scale(jit, 0.5f)));
    c->cam.up = v3(0, 1, 0);
    c->cam.fovy = fovy;
    c->cam.znear = 0.3f;
    c->cam.zfar = 500.0f;
}

// ---------------------------------------------------------------- 3d drawing

static void raft_matrix(void) {
    Mtx t, r;
    float ang = v3_len(bb.tilt);
    if (ang > 1e-4f) {
        V3 ax = v3(bb.tilt.z / ang, 0, -bb.tilt.x / ang);
        guMtxRotAxisRad(r, &ax, ang);
    } else {
        mtx_identity(r);
    }
    // the low side stays on the water: a hard lean lifts the raft instead of drowning its rim
    mtx_trs(t, v3(bb.C.x, bb.C.y + bb.bob * 0.4f + maxf(0, BB_RAFT_R * ang - 0.2f), bb.C.z), 0, v3(1, 1, 1));
    mtx_mul(s_raft, t, r);
}

float bb_deck_rise(V3 at) { return mtx_apply(s_raft, v3(at.x, BB_DECK_Y, at.z)).y - bb.C.y - BB_DECK_Y; }

static void raft_local(Mtx out, V3 pos, float yaw, V3 scale) {
    Mtx l;
    mtx_trs(l, pos, yaw, scale);
    mtx_mul(out, s_raft, l);
}

static void lean_mtx(Mtx out, V3 lean) {
    float a = v3_len(lean);
    if (a < 1e-4f) { mtx_identity(out); return; }
    V3 ax = v3(lean.z / a, 0, -lean.x / a);
    guMtxRotAxisRad(out, &ax, a);
}

// the height of the wave under something that floats at `at`, and the way it tips
static float wave_lift(V3 at, V3* tip) {
    const BbWave* w = &bb.wave;
    if (tip) *tip = v3(0, 0, 0);
    if (!w->state) return 0;
    V3 side = v3(w->dir.z, 0, -w->dir.x);
    float d = v3_dot(at, w->dir) - bb_wave_crest(), g = d / (d > 0 ? 1.3f : 2.6f), h = 1.05f * wave_height(v3_dot(at, side)) * expf(-g * g);
    if (tip) *tip = v3_scale(w->dir, 1.4f * h * g / (d > 0 ? 1.3f : 2.6f));
    return h;
}

static void alpha_on(void) { gfx_blend(BLEND_ALPHA); gfx_depth(true, false); }
static void alpha_off(void) { gfx_depth(true, true); gfx_blend(BLEND_OFF); }

// sector motion in its own frame (+x out from the middle): shaking while it warns, hinging over once it drops
static bool sector_matrix(int k, int s, Mtx out, GXColor* tint) {
    BbSeg* g = &bb.ring[k].seg[s];
    if (g->state == SEG_GONE) return false;
    *tint = color_scale(WHITE, g->shade);
    if (g->state == SEG_SOLID) {
        guMtxCopy(s_raft, out);
        return true;
    }
    float phi = k ? bb_sector_angle(k, s) : 0;
    Mtx yaw, unyaw, local, tmp, rot, a, b;
    mtx_trs(yaw, v3(0, 0, 0), -phi, v3(1, 1, 1));
    mtx_trs(unyaw, v3(0, 0, 0), phi, v3(1, 1, 1));
    mtx_identity(local);
    if (g->state == SEG_WOBBLE) {
        float lim = bb.sudden ? 0.6f : 1.3f;
        float amp = 0.3f + 0.7f * saturate(g->t / lim);
        float pulse = 0.5f + 0.5f * sinf(g->t * (10 + 10 * amp));
        guMtxRotRad(rot, 'x', sinf(g->t * 31) * 0.03f * amp);
        guMtxRotRad(tmp, 'z', sinf(g->t * 23 + 1) * 0.025f * amp);
        mtx_mul(local, rot, tmp);
        local[1][3] = -0.05f * amp + sinf(g->t * 40) * 0.02f * amp;
        *tint = color_lerp(*tint, rgb(255, 150, 110), pulse * amp * 0.7f);
    } else {
        float t = g->t, r0 = bb.ring[k].r0;
        float ang = minf(1.25f, 3.2f * t * t + 0.4f * t);
        guMtxTrans(a, -r0, 0, 0);
        guMtxRotRad(rot, 'z', -ang);
        mtx_mul(tmp, rot, a);
        guMtxTrans(b, r0 + 0.6f * t, -(t > 0.25f ? 3.6f * (t - 0.25f) * (t - 0.25f) : 0) - 0.3f * t, 0);
        mtx_mul(local, b, tmp);
    }
    mtx_mul(tmp, local, unyaw);
    mtx_mul(a, yaw, tmp);
    mtx_mul(out, s_raft, a);
    return true;
}

static void draw_panel(int k, int s, Mtx m, GXColor tint) {
    gfx_draw_tex2(m_top[k][s], m, &s_deck_tex, &s_grain_tex, 3.0f, tint, true);
    gfx_draw(m_side[k][s], m, tint);
}

static void draw_raft(void) {
    static const GXColor FLAGS[4] = {{41, 182, 236, 255}, {244, 244, 240, 255}, {28, 44, 78, 255}, {230, 70, 62, 255}};
    static const int FLAG_AT[4] = {0, 4, 7, 11};
    for (int k = 0; k < BB_RINGS; k++) {
        bool whole = k > 0;
        for (int s = 0; s < bb.ring[k].n && whole; s++) whole = bb.ring[k].seg[s].state == SEG_SOLID;
        if (whole) {
            gfx_draw_tex2(m_ring_top[k], s_raft, &s_deck_tex, &s_grain_tex, 3.0f, WHITE, true);
            gfx_draw(m_ring_side[k], s_raft, WHITE);
        }
        for (int s = 0; s < bb.ring[k].n; s++) {
            Mtx m;
            GXColor tint;
            if (!sector_matrix(k, s, m, &tint)) continue;
            Mtx core_m;
            if (k == 0 && bb.core_r < 1.34f) {
                Mtx sc;
                float kk = maxf(bb.core_r, 0.01f) / 1.35f;
                guMtxScale(sc, kk, 1, kk);
                mtx_mul(core_m, m, sc);
                guMtxCopy(core_m, m);
                tint = color_lerp(tint, rgb(255, 150, 110), 0.5f + 0.5f * sinf(bb.time * 16));
            }
            if (!whole) draw_panel(k, s, m, tint);
            if (k == 0) gfx_draw(m_decal, m, WHITE);
            if (k == BB_RINGS - 1)
                for (int f = 0; f < 4; f++) {
                    if (FLAG_AT[f] != s) continue;
                    Mtx fl, w;
                    float half = PI_F / bb.ring[k].n;
                    float a = bb_sector_angle(k, s) - half;
                    V3 pp = polar(BB_RAFT_R - 0.18f, a, BB_DECK_Y);
                    float flap = sinf(bb.time * 4.0f + s) * 0.18f;
                    mtx_trs(fl, pp, -a + PI_F * 0.5f + flap, v3(1, 1, 1 + 0.15f * sinf(bb.time * 9 + s)));
                    mtx_mul(w, m, fl);
                    gfx_draw(m_flag, w, FLAGS[f]);
                }
        }
    }
}

// the deck hides up to half of the lagoon, so its depth goes first: no sand or water is shaded under it
static void mask_deck(void) {
    for (int k = 1; k < BB_RINGS; k++) {
        int n = bb.ring[k].n, solid = 0;
        for (int s = 0; s < n; s++) solid += bb.ring[k].seg[s].state == SEG_SOLID;
        if (solid == n) { gfx_draw_depth(m_ring_top[k], s_raft); continue; }
        for (int s = 0; s < n; s++)
            if (bb.ring[k].seg[s].state == SEG_SOLID) gfx_draw_depth(m_top[k][s], s_raft);
    }
}

// what shows through the water: panels on their way down and the tubes of whoever fell in
static void draw_sunken(void) {
    for (int k = 0; k < BB_RINGS; k++)
        for (int s = 0; s < bb.ring[k].n; s++) {
            Mtx m;
            GXColor tint;
            if (bb.ring[k].seg[s].state == SEG_DROP && sector_matrix(k, s, m, &tint)) draw_panel(k, s, m, tint);
        }
    for (int i = 0; i < bb.n; i++) {
        BbPlayer* p = &bb.pl[i];
        if (p->state != PS_SWIM) continue;
        Mtx m;
        mtx_trs(m, bb_world(v3(p->pos.x, p->pos.y + TUBE_Y + wave_lift(p->pos, NULL), p->pos.z)), 0, v3(0.97f, 1, 0.97f));
        gfx_draw(m_tube_far, m, PLAYER_COLORS[i]);
    }
}

static void water_mtx(Mtx m, V3 at, float yaw, float k) { mtx_trs(m, bb_world(v3(at.x, 0.06f, at.z)), yaw, v3(k, 1, k)); }

static void foam(const Mesh* mesh, V3 at, float yaw, float k, float alpha) {
    Mtx m;
    water_mtx(m, at, yaw, k);
    gfx_draw_tex(mesh, m, &s_foam_tex, rgba(255, 255, 255, (u8)(255 * alpha)), false);
}

static bool ping_now(const BbPing* p, float* r, GXColor* c) {
    float t = (bb.time - p->born) / maxf(p->life, 0.01f);
    if (t >= 1) return false;
    *r = p->size * 0.95f * (0.3f + ease_out_cubic(t));
    *c = with_alpha(p->c, p->c.a / 255.0f * (1 - t));
    return true;
}

// painted straight onto the water, whatever the swell does: the raft and the riders are drawn over it
static void draw_foam(void) {
    gfx_blend(BLEND_ALPHA);
    gfx_depth(false, false);
    gfx_cull(GX_CULL_NONE);
    float wash = 0.8f + 0.2f * sinf(bb.time * 2.1f), lap = 1 + 0.01f * sinf(bb.time * 1.3f);
    const int rim = BB_RINGS - 1;
    bool whole[BB_RINGS];
    for (int k = 0; k < BB_RINGS; k++) {
        whole[k] = k || bb.core_r >= bb.ring[0].r1;
        for (int s = 0; s < bb.ring[k].n && whole[k]; s++) whole[k] = bb.ring[k].seg[s].state < SEG_DROP;
    }
    if (whole[rim] && whole[rim - 1]) foam(m_foam_rim, v3(0, 0, 0), -bb.ring[rim].off, lap, wash);
    if ((!whole[1] || !whole[0]) && bb.ring[0].seg[0].state < SEG_DROP) foam(m_foam[0], v3(0, 0, 0), 0, bb.core_r / bb.ring[0].r1, wash);
    for (int k = 1; k < BB_RINGS; k++) {
        if (whole[k] && whole[k - 1] && (k == rim || whole[k + 1])) continue;
        for (int s = 0, n = bb.ring[k].n; s < n; s++) {
            if (bb.ring[k].seg[s].state >= SEG_DROP) continue;
            float yaw = -bb_sector_angle(k, s);
            foam(m_foam[k], v3(0, 0, 0), yaw, lap, wash);
            for (int e = 0; e < 2; e++)
                if (bb.ring[k].seg[(s + (e ? 1 : n - 1)) % n].state >= SEG_DROP) foam(m_foam_end[k][e], v3(0, 0, 0), yaw, lap, wash);
        }
    }
    for (int i = 0; i < bb.n; i++)
        if (bb.pl[i].state == PS_SWIM) foam(m_foam_tube, bb.pl[i].pos, bb.time * 0.3f + i, 1, 0.6f * wash);
    if (bb.ball.state == 3) foam(m_foam_tube, bb.ball.pos, bb.time * 0.4f, 0.9f, 0.5f * wash);
    for (int i = 0; i < BB_SPLASHES; i++) {
        const BbSplash* p = &bb.splash[i];
        float t = (bb.time - p->born) / BB_SPLASH_T;
        if (p->size > 0 && t < 1) foam(m_foam_patch, p->at, i * 1.7f, p->size * (0.6f + 1.3f * ease_out_cubic(t)), 0.95f * (1 - smoothstep(0.25f, 1, t)));
    }
    for (int i = 0; i < BB_PINGS; i++) {
        Mtx m;
        GXColor c;
        float r;
        if (bb.ping[i].at.y > 0.2f || !ping_now(&bb.ping[i], &r, &c)) continue;
        water_mtx(m, bb.ping[i].at, 0, r);
        gfx_draw_unlit(m_ping, m, c);
    }
    gfx_cull(GX_CULL_BACK);
    alpha_off();
}

// the crown goes up first and falls outwards, then the hole it left throws up a narrow jet
static void draw_crowns(void) {
    alpha_on();
    gfx_cull(GX_CULL_NONE);
    for (int i = 0; i < BB_SPLASHES; i++) {
        const BbSplash* p = &bb.splash[i];
        for (int jet = 0; jet < 2 && p->size > 0; jet++) {
            float t = (bb.time - p->born - (jet ? 0.14f : 0)) / (jet ? 0.8f : 0.7f);
            if (t <= 0 || t >= 1) continue;
            float up = powf(t, 0.7f), h = p->size * (jet ? 1.9f : 1.15f) * 4 * up * (1 - up);
            float r = p->size * (jet ? 0.26f + 0.12f * t : 0.5f + 0.75f * ease_out_cubic(t));
            Mtx m;
            mtx_trs(m, bb_world(p->at), i * 2.1f + jet, v3(r, h, r));
            gfx_draw_tex(m_crown, m, &s_foam_tex, rgba(255, 255, 255, (u8)(250 * (jet ? smoothstep(0, 0.3f, t) : 1) * (1 - smoothstep(0.5f, 1, t)))), false);
        }
    }
    gfx_cull(GX_CULL_BACK);
    alpha_off();
}

static void draw_blob_at(V3 bay_on_deck, float r, float a) {
    Mtx m;
    raft_local(m, v3(bay_on_deck.x, BB_DECK_Y + 0.012f, bay_on_deck.z), 0, v3(r, 1, r));
    gfx_draw_unlit(m_blob, m, rgba(20, 26, 46, (u8)(a * 255)));
}

static int leader_mask(void) {
    int best = 0, mask = 0;
    for (int i = 0; i < bb.n; i++) best = bb.pl[i].wins > best ? bb.pl[i].wins : best;
    if (!best || bb.mode == MODE_LADDER) return 0;
    for (int i = 0; i < bb.n; i++)
        if (bb.pl[i].wins == best) mask |= 1 << i;
    return mask;
}

static void draw_ground_marks(void) {
    Mtx m;
    alpha_on();
    if (bb.ball.state == 1) {
        // where the ball is about to land
        float t = saturate(1 - (bb.ball.pos.y - BB_DECK_Y) / 16.0f), pr = 0.95f + 0.1f * sinf(bb.time * 18);
        draw_blob_at(bb.ball.pos, 0.4f + 0.5f * t, 0.25f + 0.35f * t);
        raft_local(m, v3(bb.ball.pos.x, BB_DECK_Y + 0.02f, bb.ball.pos.z), 0, v3(pr, 1, pr));
        gfx_draw_unlit(m_annulus, m, rgba(255, 120, 80, 210));
    }
    for (int i = 0; i < BB_PINGS; i++) {
        GXColor c;
        float r;
        if (bb.ping[i].at.y <= 0.2f || !ping_now(&bb.ping[i], &r, &c)) continue;
        raft_local(m, v3(bb.ping[i].at.x, BB_DECK_Y + 0.03f, bb.ping[i].at.z), 0, v3(r, 1, r));
        gfx_draw_unlit(m_ping, m, c);
    }
    int lead = leader_mask();
    float base = -atan2f(bb.fwd.z, bb.fwd.x);
    for (int i = 0; i < bb.n; i++) {
        BbPlayer* p = &bb.pl[i];
        if (p->state != PS_DECK) continue;
        if (i == bb.cele_slot && p->edge_d < 1.1f) continue;   // no deck under the whole ring
        GXColor col = PLAYER_COLORS[i];
        V3 at = v3(p->pos.x, BB_DECK_Y + 0.02f, p->pos.z);
        bool win = bb_in_power_window(p), late = p->held_t > BB_CHARGE_T + BB_POWER_WIN;
        // one ring in the slot colour under every tube, gold for whoever leads. it is also the charge gauge
        float r = win ? 1.12f + 0.03f * sinf(bb.time * 40) : 1.06f;
        raft_local(m, at, base, v3(r, 1, r));
        GXColor ring = (lead >> i) & 1 ? rgba(255, 200, 60, 230) : with_alpha(col, bb.setup.human[i] ? 0.7f : 0.45f);
        gfx_draw_unlit(m_annulus, m, p->charging ? rgba(10, 18, 36, 130) : ring);
        if (p->brace) {
            float pr = 1.24f + 0.03f * sinf(bb.time * 20);
            raft_local(m, at, 0, v3(pr, 1, pr));
            gfx_draw_unlit(m_annulus, m, p->brace_t <= BB_PARRY_WIN ? rgba(150, 230, 255, 240) : rgba(220, 236, 250, 170));
        }
        if (!p->charging) continue;
        raft_local(m, v3_add(at, v3(0, 0.004f, 0)), base, v3(r, 1, r));
        int lit = (int)(p->charge * CHARGE_SEGS + 0.5f);
        GXColor c = win ? color_lerp(WHITE, rgb(255, 236, 150), 0.5f + 0.5f * sinf(bb.time * 40)) : late ? with_alpha(color_scale(col, 0.7f), 0.85f) : col;
        if (lit > 0) gfx_draw_unlit(m_arc[clampi(lit, 1, CHARGE_SEGS)], m, c);
        V3 dir = v3(p->in.aim.x - p->pos.x, 0, p->in.aim.z - p->pos.z);
        if (v3_len(dir) < 0.3f) dir = v3(sinf(p->face), 0, cosf(p->face));
        dir = v3_norm(dir);
        raft_local(m, v3_add(at, v3_scale(dir, BB_TUBE_R + 0.4f)), atan2f(dir.x, dir.z), v3(0.9f + 0.4f * p->charge, 1, 0.7f + 1.9f * p->charge));
        gfx_draw_unlit(m_arrow, m, win ? rgba(255, 255, 255, 230) : with_alpha(col, 0.8f));
    }
    alpha_off();
}

// a strap in the rider's own frame: from the tube's, through the seat and the spine's lean
static V3 grip_at(float side, float tube_y, float spine, float k) {
    float y = tube_y + TUBE_THK + 0.03f - SEAT_Y, z = 0.02f - SEAT_Z, c = cosf(spine), s = sinf(spine);
    return v3(side * HANDLE_X / k, (y * c - z * s) / k, (y * s + z * c) / k);
}

static void draw_player(int i) {
    BbPlayer* p = &bb.pl[i];
    if (p->state == PS_UNDER) return;
    bool party = i == bb.cele_slot && p->state == PS_DECK;
    float hop = party ? 0.16f * fabsf(sinf(bb.time * 5.2f)) : 0;
    Mtx base, t, r, m;
    if (p->state == PS_DECK) {
        V3 lv = p->lean;
        if (p->stun > 0.3f) lv = v3_add(lv, v3(sinf(bb.time * 9) * 0.08f, 0, cosf(bb.time * 9) * 0.08f));
        lean_mtx(r, lv);
        mtx_trs(t, v3(p->pos.x, p->pos.y + hop, p->pos.z), 0, v3(1, 1, 1));
        mtx_mul(t, t, r);
        mtx_mul(base, s_raft, t);
    } else {
        // tumbling, it turns about the middle of the tube; afloat, it rocks on the water
        V3 tip = v3(0, 0, 0);
        float lift = p->state == PS_SWIM ? wave_lift(p->pos, &tip) : 0;
        if (p->state == PS_FALL) guMtxRotAxisRad(r, &p->tumble_axis, p->tumble);
        else lean_mtx(r, v3_add(tip, v3(sinf(bb.time * 1.7f + i) * 0.08f, 0, cosf(bb.time * 1.3f + i) * 0.08f)));
        mtx_trs(t, bb_world(v3(p->pos.x, p->pos.y + TUBE_Y + lift, p->pos.z)), 0, v3(1, 1, 1));
        mtx_mul(t, t, r);
        guMtxTrans(m, 0, -TUBE_Y, 0);
        mtx_mul(base, t, m);
    }
    mtx_trs(m, v3(0, 0, 0), p->face + p->twist, v3(1, 1, 1));
    mtx_mul(base, base, m);
    float sq = p->sq - (p->charging ? 0.22f * p->charge : 0) - (p->brace ? 0.18f : 0);
    float sy = 1 + sq * 0.6f, sxz = 1 - sq * 0.35f;
    mtx_trs(m, v3(0, TUBE_Y * sy, 0), 0, v3(sxz, sy, sxz));
    mtx_mul(t, base, m);
    gfx_gloss(0.6f);
    gfx_draw(gfx_in_shadow_pass() ? m_tube_far : m_tube[i], t, WHITE);
    gfx_gloss(0);

    // the rider: hips in the hole, heels up on the front, a hand on each strap. every build is scaled to reach
    const Peb* pb = &bb.setup.peb[i];
    PebPose ps = p->pose;
    float k = BB_RIDER / (0.9f + 0.2f * pb->height / 255.0f), spine = RECLINE - 0.06f - ps.lean;
    for (int h = 0; h < 2; h++) {
        float side = h ? 1.0f : -1.0f, w = bb.time * 11 + h * PI_F;
        ps.hand_w[h] = 1;
        if (party) ps.hand_at[h] = v3(side * 0.2f, 0.45f + 0.04f * sinf(bb.time * 10.4f + h), 0.05f);
        else if (p->state == PS_FALL || p->lip_t > 0) ps.hand_at[h] = v3(side * 0.27f, 0.32f + 0.09f * sinf(w), 0.09f * cosf(w));
        else ps.hand_at[h] = grip_at(side, TUBE_Y * sy, spine, k);
    }
    mtx_trs_local(m, v3(0, SEAT_Y * sy, SEAT_Z), v3(-RECLINE, 0, 0), v3(k, k, k));
    mtx_mul(t, base, m);
    guMtxTrans(m, 0, -0.075f, 0.05f);   // the seated pose keeps its hips here
    mtx_mul(t, t, m);
    // a rider keeps hands and shoes however far the camera pulls back
    if (gfx_in_shadow_pass()) peb_draw_lod(pb, &ps, t, 1);
    else peb_draw_lod(pb, &ps, t, clampi(peb_lod_for(v3(t[0][3], t[1][3], t[2][3])), 0, 1));
}

static void draw_ball(void) {
    BbBall* b = &bb.ball;
    if (!b->state) return;
    float s = b->sq;
    V3 sc = v3(0.62f * (1 + s * 0.3f), 0.62f * (1 - s * 0.45f), 0.62f * (1 + s * 0.3f));
    Mtx r, t, m, sm;
    guMtxScale(sm, sc.x, sc.y, sc.z);
    mtx_mul(r, sm, b->rot);
    V3 at = v3(b->pos.x, b->pos.y + sc.y, b->pos.z);
    if (b->state == 2 && bb_supported(b->pos.x, b->pos.z)) {
        mtx_trs(t, at, 0, v3(1, 1, 1));
        mtx_mul(m, s_raft, t);
    } else {
        if (b->state == 3) at.y += wave_lift(at, NULL);
        mtx_trs(m, bb_world(at), 0, v3(1, 1, 1));
    }
    mtx_mul(t, m, r);
    gfx_gloss(0.5f);
    gfx_draw(m_ball, t, WHITE);
    gfx_gloss(0);
}

static void draw_wave(void) {
    const BbWave* w = &bb.wave;
    if (!w->state) return;
    float s = bb_wave_crest(), up = smoothstep(0, 0.8f, w->t) * smoothstep(36.0f, 28.0f, s);
    Mtx m;
    mtx_trs(m, bb_world(v3(w->dir.x * s, 0.5f * (up - 1), w->dir.z * s)), atan2f(w->dir.x, w->dir.z), v3(1, 1, 1));
    alpha_on();
    gfx_draw_tex(m_wave, m, &s_water_tex, rgba(255, 255, 255, (u8)(255 * up)), false);
    gfx_draw_tex(m_wave_foam, m, &s_foam_tex, rgba(255, 255, 255, (u8)(255 * up)), false);
    alpha_off();
}

static void draw_lane(void) {
    Mtx m;
    mtx_trs(m, bb_world(v3(0, sinf(bb.time * 1.3f) * 0.04f, 0)), 0, v3(1, 1, 1));
    gfx_draw(m_lane, m, WHITE);
}

// spectator boats just outside the lane line
static void draw_boats(void) {
    for (int b = 0; b < 2; b++) {
        float side = b ? 1.0f : -1.0f;
        V3 at = v3_add(v3_scale(bb.right, side * 14.0f), v3_scale(bb.fwd, b ? 4.5f : 2.0f));
        float yaw = -atan2f(bb.fwd.z, bb.fwd.x) + side * 0.12f;
        float bob = sinf(bb.time * 1.4f + b * 2) * 0.06f;
        float roll = sinf(bb.time * 1.1f + b) * 0.035f;
        Mtx m, r;
        V3 tip;
        at.y = bob + wave_lift(at, &tip);
        lean_mtx(r, tip);
        mtx_trs_euler(m, v3(0, 0, 0), v3(roll * 0.4f, yaw, roll), v3(1, 1, 1));
        mtx_mul(m, r, m);
        at = bb_world(at);
        m[0][3] = at.x; m[1][3] = at.y; m[2][3] = at.z;
        gfx_draw(m_boat, m, WHITE);
        for (int k = 0; k < 3; k++) {
            int idx = b * 3 + k;
            const Peb* pb = bb_cast_pick(idx * 7 + 3, bb.n);
            PebPose pose;
            pose_reset(&pose);
            float ct = bb.time - idx * 0.13f;
            bool cheer = bb.cheer_t > 0;
            pose.anim = cheer ? PEB_CHEER : ((int)(ct / 3.0f + idx) % 4 == 0 ? PEB_WAVE : PEB_IDLE);
            pose.t = ct;
            pose.face = cheer ? FACE_GRIN : FACE_AUTO;
            V3 lp = v3(k * 0.95f - 1.15f, 0.12f, k == 1 ? 0.12f : -0.1f);
            V3 wp = mtx_apply(m, lp);
            float fy = atan2f(bb.C.x - wp.x, bb.C.z - wp.z);
            mtx_trs(r, wp, fy, v3(0.9f, 0.9f, 0.9f));
            peb_draw_lod(pb, &pose, r, peb_lod_for(wp));
        }
    }
}

static void draw_buoys(void) {
    for (int k = 0; k < 4; k++) {
        float a = k * TAU_F / 4 + 0.785f;
        Mtx m;
        V3 at = polar(BB_LANE_R, a, sinf(bb.time * 1.6f + k) * 0.06f);
        at.y += wave_lift(at, NULL);
        mtx_trs(m, bb_world(at), a, v3(0.7f, 0.7f, 0.7f));
        world_draw_buoy(m, sinf(bb.time * 1.6f + k));
    }
}

static int s_shadow[MAX_PLAYERS + 1];

// riders, tubes and the ball cast their true outlines onto the deck
static void shadow_pass(void) {
    for (int i = 0; i <= MAX_PLAYERS; i++) s_shadow[i] = -1;
    for (int i = 0; i < bb.n; i++) {
        BbPlayer* p = &bb.pl[i];
        if (p->state != PS_DECK) continue;
        s_shadow[i] = gfx_shadow_begin(bb_world(v3(p->pos.x, p->pos.y + 0.6f, p->pos.z)), 1.1f);
        if (s_shadow[i] < 0) continue;
        draw_player(i);
        gfx_shadow_end();
    }
    if (bb.ball.state == 2 && bb_supported(bb.ball.pos.x, bb.ball.pos.z)) {
        s_shadow[MAX_PLAYERS] = gfx_shadow_begin(bb_world(v3(bb.ball.pos.x, bb.ball.pos.y + 0.62f, bb.ball.pos.z)), 0.8f);
        if (s_shadow[MAX_PLAYERS] >= 0) { draw_ball(); gfx_shadow_end(); }
    }
}

void bb_draw_world(void) {
    raft_matrix();
    shadow_pass();
    gfx_camera(&bb.cam.cam);
    world_draw_sky();
    mask_deck();
    world_draw_island();
    draw_lane();
    draw_boats();
    draw_buoys();
    draw_sunken();
    world_draw_sea(bb.C.y);
    draw_foam();
    draw_raft();
    float over = bb.C.y + BB_DECK_Y + 0.7f * v3_len(bb.tilt);
    for (int i = 0; i <= MAX_PLAYERS; i++)
        if (s_shadow[i] >= 0) gfx_shadow_cast(s_shadow[i], over + bb_deck_rise(i < MAX_PLAYERS ? bb.pl[i].pos : bb.ball.pos), 0.45f);
    draw_ground_marks();
    for (int i = 0; i < bb.n; i++) draw_player(i);
    draw_ball();
    draw_crowns();
    draw_wave();
    fx_draw();
}
