// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// solid things: the builders leave a simple shape for every building and big rock they draw, and
// world_solid_dist answers how far away the nearest one is. a coarse grid keeps a query to a few shapes
#include "world_internal.h"
#include "test.h"

// house: a box standing on the ground, turned by yaw, under a hip roof. tube: a to b, stretched along world x
typedef struct { V3 a, b; float ra, rb, wide, hx, hz, cs, sn, roof, top; bool house; } Solid;

#define MAX_SOLIDS 96
#define CELL 8.0f
#define CELL_N 26
#define CELL_X0 (-CELL * CELL_N * 0.5f)
#define PER_CELL 15
static Solid s_solid[MAX_SOLIDS];
static int s_n;
static u8 s_cell[CELL_N * CELL_N][PER_CELL + 1];   // solids within reach of a cell, counted from 1, 0 ends the list

static Solid* add(void) {
    if (g_wb_lod || s_n >= MAX_SOLIDS) return NULL;   // the far stand-ins are the same buildings again
    return &s_solid[s_n++];
}

void wo_house(V3 eaves, float w, float d, float yaw, float roof) {
    Solid* s = add();
    if (s) *s = (Solid){.a = eaves, .hx = w * 0.5f, .hz = d * 0.5f, .cs = cosf(yaw), .sn = sinf(yaw), .roof = roof, .top = eaves.y + roof, .house = true};
}

void wo_tube(V3 a, V3 b, float ra, float rb, float wide) {
    Solid* s = add();
    if (s) *s = (Solid){.a = a, .b = b, .ra = ra, .rb = rb, .wide = wide, .top = maxf(a.y + ra, b.y + rb)};
}

void wo_index(void) {
    int full = 0;
    for (int i = 0; i < s_n; i++) {
        const Solid* s = &s_solid[i];
        float ex = WORLD_SOLID_REACH, ez = ex, x0 = s->a.x, x1 = x0, z0 = s->a.z, z1 = z0;
        if (s->house) {
            ex += s->hx * fabsf(s->cs) + s->hz * fabsf(s->sn);
            ez += s->hx * fabsf(s->sn) + s->hz * fabsf(s->cs);
        } else {
            float r = maxf(s->ra, s->rb);
            ex += r * s->wide;
            ez += r;
            x0 = minf(s->a.x, s->b.x); x1 = maxf(s->a.x, s->b.x);
            z0 = minf(s->a.z, s->b.z); z1 = maxf(s->a.z, s->b.z);
        }
        for (int j = clampi((int)((z0 - ez - CELL_X0) / CELL), 0, CELL_N - 1); j < CELL_N && CELL_X0 + j * CELL <= z1 + ez; j++)
            for (int k = clampi((int)((x0 - ex - CELL_X0) / CELL), 0, CELL_N - 1); k < CELL_N && CELL_X0 + k * CELL <= x1 + ex; k++) {
                u8* c = s_cell[j * CELL_N + k];
                int q = 0;
                while (q < PER_CELL && c[q]) q++;
                if (q < PER_CELL) c[q] = (u8)(i + 1);
                else full++;
            }
    }
    test_log("world: %d solid shapes", s_n);
    test_expect(!full && s_n < MAX_SOLIDS, "no room for every solid (%d shapes, %d cells full)", s_n, full);
}

static float house_dist(const Solid* s, V3 p, V3* n) {
    float dx = p.x - s->a.x, dz = p.z - s->a.z, x = dx * s->cs - dz * s->sn, z = dx * s->sn + dz * s->cs;
    float ex = fabsf(x) - s->hx, ez = fabsf(z) - s->hz, ey = p.y - s->top, sx = signf(x), sz = signf(z), d;
    V3 l;
    if (ex > 0 || ey > 0 || ez > 0) {
        V3 o = v3(maxf(ex, 0), maxf(ey, 0), maxf(ez, 0));
        d = v3_len(o);
        l = v3_scale(v3(o.x * sx, o.y, o.z * sz), 1.0f / maxf(d, 1e-4f));
    } else {
        d = maxf(ex, maxf(ey, ez));
        l = d == ey ? v3(0, 1, 0) : d == ex ? v3(sx, 0, 0) : v3(0, 0, sz);
    }
    if (s->roof > 0) {
        // all four slopes have the same pitch
        float run = minf(s->hx, s->hz), k = 1.0f / sqrtf(run * run + s->roof * s->roof), up = run * k, out = s->roof * k;
        float h = (p.y - s->a.y) * up, fx = ex * out + h, fz = ez * out + h;
        if (fx > d && fx >= fz) { d = fx; l = v3(sx * out, up, 0); }
        else if (fz > d) { d = fz; l = v3(0, up, sz * out); }
    }
    *n = v3(l.x * s->cs + l.z * s->sn, l.y, l.z * s->cs - l.x * s->sn);
    return d;
}

static float tube_dist(const Solid* s, V3 p, V3* n) {
    V3 ab = v3_sub(s->b, s->a), ap = v3_sub(p, s->a);
    float t = saturate(v3_dot(ap, ab) / maxf(v3_dot(ab, ab), 1e-4f)), r = lerpf(s->ra, s->rb, t);
    V3 d = v3_sub(ap, v3_scale(ab, t)), g = v3(d.x / (s->wide * s->wide), d.y, d.z);
    float gl = v3_len(g);
    if (gl < 1e-3f) { *n = v3(0, 1, 0); return -r; }
    d.x /= s->wide;
    float l = v3_len(d);
    *n = v3_scale(g, 1.0f / gl);
    return l * (l - r) / gl;   // exact for a round tube, close enough near the skin of a stretched one
}

float world_solid_dist(V3 p, V3* n) {
    float best = WORLD_SOLID_REACH, x = (p.x - CELL_X0) / CELL, z = (p.z - CELL_X0) / CELL;
    V3 way = v3(0, 1, 0);
    if (x >= 0 && z >= 0 && x < CELL_N && z < CELL_N)
        for (const u8* c = s_cell[(int)z * CELL_N + (int)x]; *c; c++) {
            const Solid* s = &s_solid[*c - 1];
            if (p.y - s->top >= best) continue;
            V3 m;
            float d = s->house ? house_dist(s, p, &m) : tube_dist(s, p, &m);
            if (d < best) { best = d; way = m; }
        }
    if (n) *n = way;
    return best;
}
