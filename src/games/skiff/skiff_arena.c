// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// harbour layouts: collision primitives, and the stonework, pontoons and lamps built from them
#include "skiff.h"
#include "../../core/test.h"
#include "../../core/world.h"

Arena g_arena;
V3 g_org;

// ---------------------------------------------------------------- layout

static Obstacle* add_box(int kind, float x, float z, float hx, float hz, float yaw) {
    Arena* a = &g_arena;
    if (a->nobs >= MAX_OBS) return &a->obs[MAX_OBS - 1];
    Obstacle* o = &a->obs[a->nobs++];
    memset(o, 0, sizeof *o);
    o->kind = (u8)kind;
    o->x = x;
    o->z = z;
    o->hx = hx;
    o->hz = hz;
    o->yaw = yaw;
    o->c = cosf(yaw);
    o->s = sinf(yaw);
    o->alive = true;
    o->solid_ball = true;
    o->solid_boat = true;
    o->hp = 1;
    o->r = sqrtf(hx * hx + hz * hz);
    return o;
}

static Obstacle* add_round(int kind, float x, float z, float r) {
    Obstacle* o = add_box(kind, x, z, r, r, 0);
    o->round = true;
    o->r = r;
    return o;
}

#define LAMP_H  1.75f              // the far lanterns stay clear of the chips along the top
#define FILLET  1.25f              // half size of the blocks that cut the basin's corners
#define PONTOON_HX 2.9f
#define PILES   0.42f              // the piles that hold a pontoon reach this far past its ends
static void add_lamp(float x, float z, float top) {
    Arena* a = &g_arena;
    if (a->nlamps < ARRAY_LEN(a->lamps)) a->lamps[a->nlamps++] = v3(x, top, z);
}

// lantern quay: a square harbour with a stone jetty off each long wall and two floating
// pontoons, point-symmetric so every corner start is equal
static void arena_build_lantern_quay(void);

static void walls_and_spawns(void) {
    Arena* a = &g_arena;
    float hx = ARENA_HX, hz = ARENA_HZ, t = WALL_T;
    add_box(OB_WALL, 0, -hz - t * 0.5f, hx + t, t * 0.5f, 0);
    add_box(OB_WALL, 0, hz + t * 0.5f, hx + t, t * 0.5f, 0);
    add_box(OB_WALL, -hx - t * 0.5f, 0, t * 0.5f, hz, 0);
    add_box(OB_WALL, hx + t * 0.5f, 0, t * 0.5f, hz, 0);
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sz = -1; sz <= 1; sz += 2) add_box(OB_WALL, sx * hx, sz * hz, FILLET, FILLET, PI_F * 0.25f);
    float lamp_y = WALL_TOP + LAMP_H;
    for (int k = -1; k <= 1; k += 2) {
        add_lamp(k * 8.6f, -hz - t * 0.5f, lamp_y);
        add_lamp(k * 8.6f, hz + t * 0.5f, lamp_y);
    }
    float sx = hx - 2.6f, sz = hz - 2.4f;
    float sp[4][2] = {{-sx, -sz}, {sx, sz}, {sx, -sz}, {-sx, sz}};
    for (int i = 0; i < 4; i++) {
        a->spawn[i][0] = sp[i][0];
        a->spawn[i][1] = sp[i][1];
        a->spawn[i][2] = atan2f(-sp[i][0], -sp[i][1] * 0.4f);
    }
}

// boatyard basin: a stone island in the middle, two fishing boats on their moorings, piles,
// cargo, and a sandbar off the west wall that drags at a hull
static void build_boatyard(void) {
    Arena* a = &g_arena;
    a->name = "Boatyard Basin";
    walls_and_spawns();
    add_box(OB_JETTY, 0, 0, 1.6f, 1.1f, 0);
    // lying alongside the quay, the box as long and as wide as the hull drawn in it
    add_box(OB_HULL, -5.0f, -ARENA_HZ + 1.0f, 0.74f, 1.68f, PI_F * 0.5f);
    add_box(OB_HULL, 5.0f, ARENA_HZ - 1.0f, 0.74f, 1.68f, -PI_F * 0.5f);
    add_round(OB_POST, 6.5f, -3.5f, 0.24f);
    add_round(OB_POST, -6.5f, 3.5f, 0.24f);
    add_round(OB_POST, 9.0f, 3.0f, 0.24f);
    Obstacle* o = add_box(OB_CRATES, 8.0f, 0.0f, 0.62f, 0.62f, 0.5f);
    o = add_box(OB_CRATES, -8.0f, -2.5f, 0.62f, 0.62f, 1.1f);
    o->variant = 1;
    add_round(OB_BARRELS, 3.0f, -5.0f, 0.62f);
    add_round(OB_BARRELS, -3.0f, 5.2f, 0.62f);
    add_lamp(0, 0, WALL_TOP + LAMP_H);
    a->sand_x = -7.5f;
    a->sand_z = 0.5f;
    a->sand_r = 3.2f;
}

void arena_build(int layout) {
    memset(&g_arena, 0, sizeof g_arena);
    if (layout == LAYOUT_BOATYARD) build_boatyard();
    else arena_build_lantern_quay();
}

void arena_current(float x, float z, float* vx, float* vz) {
    float k = g_arena.current;
    // a basin-wide counter-clockwise eddy, strongest along the walls
    *vx = k * z / ARENA_HZ;
    *vz = -k * x / ARENA_HX * 0.62f;
}

float arena_shallow(float x, float z) {
    if (g_arena.sand_r <= 0) return 0;
    float d = sqrtf((x - g_arena.sand_x) * (x - g_arena.sand_x) + (z - g_arena.sand_z) * (z - g_arena.sand_z) * 1.6f);
    return smoothstep(g_arena.sand_r, g_arena.sand_r * 0.45f, d);
}

static void arena_build_lantern_quay(void) {
    Arena* a = &g_arena;
    a->name = "Lantern Quay";
    float hz = ARENA_HZ;
    walls_and_spawns();
    add_box(OB_JETTY, -3.2f, -hz + 1.55f, 0.85f, 1.6f, 0);
    add_box(OB_JETTY, 3.2f, hz - 1.55f, 0.85f, 1.6f, 0);
    add_box(OB_PONTOON, -7.0f, 2.3f, PONTOON_HX + PILES, 0.55f, 0);
    add_box(OB_PONTOON, 7.0f, -2.3f, PONTOON_HX + PILES, 0.55f, 0);
    Obstacle* o;
    o = add_box(OB_CRATES, 2.4f, -2.0f, 0.62f, 0.62f, 0.3f);
    o->solid_ball = true;
    o = add_box(OB_CRATES, -2.4f, 2.0f, 0.62f, 0.62f, 0.3f + PI_F);
    o->variant = 1;
    o = add_round(OB_BARRELS, -10.2f, -3.6f, 0.62f);
    o = add_round(OB_BARRELS, 10.2f, 3.6f, 0.62f);
    o->variant = 1;
    add_round(OB_POST, -11.0f, 3.4f, 0.24f);
    add_round(OB_POST, 11.0f, -3.4f, 0.24f);
    // a timber log boom hinged at each jetty tip: it lies along the jetty, then swings across
    for (int s = -1; s <= 1; s += 2) {
        Obstacle* b = add_box(OB_BOOM, 0, 0, 2.3f, 0.22f, 0);
        b->px = s * 3.2f;
        b->pz = s * (hz - 3.3f);
        b->yaw0 = s < 0 ? PI_F * 0.5f : -PI_F * 0.5f;
        b->yaw1 = s < 0 ? 0.0f : -PI_F;
    }
    a->boom_at = 18.0f;

    add_lamp(-3.75f, -hz + 3.0f, WALL_TOP + LAMP_H);   // clear of the pile the boom hangs on
    add_lamp(3.75f, hz - 3.0f, WALL_TOP + LAMP_H);
}

// ---------------------------------------------------------------- queries

// closest point on an obstacle's outline to (x, z), in arena space; inside = true if (x, z) is within
static void closest(const Obstacle* o, float x, float z, float* cx, float* cz, bool* inside) {
    if (o->round) {
        float dx = x - o->x, dz = z - o->z, d = sqrtf(dx * dx + dz * dz);
        *inside = d < o->r;
        if (d < 1e-5f) {
            dx = 1;
            d = 1;
        }
        *cx = o->x + dx / d * o->r;
        *cz = o->z + dz / d * o->r;
        return;
    }
    // into the box frame (yaw as mtx_trs: local +x -> (c, -s))
    float dx = x - o->x, dz = z - o->z;
    float lx = o->c * dx - o->s * dz, lz = o->s * dx + o->c * dz;
    bool in = fabsf(lx) < o->hx && fabsf(lz) < o->hz;
    float qx = clampf(lx, -o->hx, o->hx), qz = clampf(lz, -o->hz, o->hz);
    if (in) {
        // nearest face
        float px = o->hx - fabsf(lx), pz = o->hz - fabsf(lz);
        if (px < pz) qx = signf(lx) * o->hx;
        else qz = signf(lz) * o->hz;
    }
    *inside = in;
    *cx = o->x + o->c * qx + o->s * qz;
    *cz = o->z - o->s * qx + o->c * qz;
}

bool arena_push_circle(float* x, float* z, float r, float* nx, float* nz, int* hit_obs) {
    bool any = false;
    for (int it = 0; it < 2; it++)
        for (int i = 0; i < g_arena.nobs; i++) {
            const Obstacle* o = &g_arena.obs[i];
            if (!o->alive || !o->solid_boat) continue;
            float dx0 = *x - o->x, dz0 = *z - o->z;
            if (dx0 * dx0 + dz0 * dz0 > (o->r + r + 0.5f) * (o->r + r + 0.5f)) continue;
            float cx, cz;
            bool in;
            closest(o, *x, *z, &cx, &cz, &in);
            float dx = *x - cx, dz = *z - cz, d = sqrtf(dx * dx + dz * dz);
            if (!in && d >= r) continue;
            float ux, uz;
            if (d < 1e-5f) {
                ux = dx0;
                uz = dz0;
                float l = sqrtf(ux * ux + uz * uz) + 1e-6f;
                ux /= l;
                uz /= l;
            } else {
                ux = dx / d;
                uz = dz / d;
            }
            if (in) {
                ux = -ux;
                uz = -uz;
            }
            float push = in ? d + r : r - d;
            *x += ux * push;
            *z += uz * push;
            *nx = ux;
            *nz = uz;
            if (hit_obs) *hit_obs = i;
            any = true;
        }
    return any;
}

bool arena_has_room(float x, float z, float r) {
    for (int i = 0; i < g_arena.nobs; i++) {
        const Obstacle* o = &g_arena.obs[i];
        float dx = x - o->x, dz = z - o->z, reach = o->r + r, cx, cz;
        if (!o->alive || !o->solid_boat || dx * dx + dz * dz > reach * reach) continue;
        bool in;
        closest(o, x, z, &cx, &cz, &in);
        if (in || (x - cx) * (x - cx) + (z - cz) * (z - cz) < r * r) return false;
    }
    return true;
}

int arena_ball_hit(float x, float z, float r, float* nx, float* nz) {
    for (int i = 0; i < g_arena.nobs; i++) {
        const Obstacle* o = &g_arena.obs[i];
        if (!o->alive || !o->solid_ball) continue;
        float dx0 = x - o->x, dz0 = z - o->z;
        if (dx0 * dx0 + dz0 * dz0 > (o->r + r + 0.3f) * (o->r + r + 0.3f)) continue;
        float cx, cz;
        bool in;
        closest(o, x, z, &cx, &cz, &in);
        float dx = x - cx, dz = z - cz, d = sqrtf(dx * dx + dz * dz);
        if (!in && d >= r) continue;
        if (d < 1e-5f) {
            dx = dx0;
            dz = dz0;
            d = sqrtf(dx * dx + dz * dz) + 1e-6f;
        }
        float s = in ? -1.0f : 1.0f;
        *nx = s * dx / d;
        *nz = s * dz / d;
        return i;
    }
    return -1;
}

bool arena_point_solid(float x, float z, float pad) {
    for (int i = 0; i < g_arena.nobs; i++) {
        const Obstacle* o = &g_arena.obs[i];
        if (o->kind == OB_CRATES || o->kind == OB_BARRELS || o->kind == OB_BOOM) continue;
        float dx = x - o->x, dz = z - o->z, reach = o->r + pad + 0.01f, cx, cz;
        if (dx * dx + dz * dz > reach * reach) continue;
        bool in;
        closest(o, x, z, &cx, &cz, &in);
        if (in) return true;
        if (pad > 0 && (x - cx) * (x - cx) + (z - cz) * (z - cz) < pad * pad) return true;
    }
    return false;
}

bool arena_point_masonry(float x, float z) {
    for (int i = 0; i < g_arena.nobs; i++) {
        const Obstacle* o = &g_arena.obs[i];
        if (o->kind != OB_WALL && o->kind != OB_JETTY) continue;
        float cx, cz;
        bool in;
        closest(o, x, z, &cx, &cz, &in);
        if (in) return true;
    }
    return false;
}

// ---------------------------------------------------------------- meshes

static Mesh *s_m_stone, *s_m_coping, *s_m_iron, *s_m_deck, *s_m_floats, *s_m_piles, *s_m_glass, *s_m_tyres;
static Mesh *s_m_crates, *s_m_barrels, *s_m_weed, *s_m_boom;

#define C_STONE   rgb(150, 148, 142)
#define C_COPING  rgb(124, 122, 134)     // dusk grey: the boats and the lanterns are the bright things here
#define C_NOSING  rgb(196, 180, 160)
#define C_IRON    rgb(46, 50, 56)
#define C_TEAK    rgb(160, 138, 112)
#define C_TEAK_D  rgb(110, 92, 74)
#define C_PILE    rgb(92, 74, 60)
#define C_FLOAT   rgb(70, 76, 82)
#define C_RUBBER  rgb(36, 36, 38)

// harbour stone darkens and greens toward the waterline: dry, splash-wet band, weed, then the deep
static void bake_wet(Mesh* m) {
    for (int i = 0; i < m->nverts; i++) {
        float y = m->pos[i * 3 + 1];
        float k = 1.0f, g = 1.0f;
        if (y < 0.06f) k = 0.30f, g = 1.12f;
        else if (y < 0.40f) {
            float u = smoothstep(0.06f, 0.40f, y);
            k = lerpf(0.42f, 0.82f, u);
            g = lerpf(1.10f, 1.0f, u);
        } else if (y < 0.75f) k = lerpf(0.82f, 1.0f, smoothstep(0.40f, 0.75f, y));
        u8* c = &m->clr[i * 4];
        c[0] = (u8)clampf(c[0] * k * (2.0f - g), 0, 255);
        c[1] = (u8)clampf(c[1] * k, 0, 255);
        c[2] = (u8)clampf(c[2] * k * (2.0f - g) * 0.98f, 0, 255);
    }
    DCFlushRange(m->clr, m->nverts * 4);
}

// a block's long axis becomes its local x, so joints and slabs run along the wall
static void long_frame(const Obstacle* o, float* L, float* W, float* yaw) {
    bool swap = o->hz > o->hx;
    *L = swap ? o->hz : o->hx;
    *W = swap ? o->hx : o->hz;
    *yaw = o->yaw + (swap ? PI_F * 0.5f : 0);
}

// stacked courses so the wet band has vertices to shade. a corner fillet shows only the face across the corner
static void masonry(const Obstacle* o) {
    static const float YS[4] = {-1.4f, 0.06f, 0.40f, WALL_TOP - 0.16f};
    float L, W, yaw;
    long_frame(o, &L, &W, &yaw);
    for (int k = 0; k < 3; k++) {
        float y0 = YS[k], y1 = YS[k + 1];
        if (o->kind == OB_WALL && o->yaw != 0) {
            V3 n = v3_norm(v3(-o->x / ARENA_HX, 0, -o->z / ARENA_HZ)), t = v3(-n.z, 0, n.x), c = v3(o->x + n.x * FILLET, 0, o->z + n.z * FILLET);
            u16 i[4];
            V3 q[4];
            for (int v = 0; v < 4; v++) {
                float a = (v == 1 || v == 2) ? FILLET : -FILLET, y = v < 2 ? y0 : y1;
                q[v] = v3(c.x + t.x * a, y, c.z + t.z * a);
                i[v] = mb_vert_uv(q[v], n, C_STONE, a / 2.6f, (v < 2 ? y0 - y1 : y1 - y0) * 0.5f / 2.6f);
            }
            sk_quad_out(i[0], i[1], i[2], i[3], q[0], q[1], q[2], n);
            continue;
        }
        sk_box_uv(v3(o->x, (y0 + y1) * 0.5f, o->z), v3(L * 2, y1 - y0, W * 2), v3(0, yaw, 0), C_STONE, 2.6f);
    }
}

// ---- the capping slabs: one ring round the basin, one course per jetty, no two in the same plane
#define LIP     0.07f              // overhang past the wall face
#define BEVEL   0.05f

// stone under a lantern takes its light
static GXColor lamplit(float x, float z, GXColor c) {
    float w = 0;
    for (int i = 0; i < g_arena.nlamps; i++) {
        float dx = x - g_arena.lamps[i].x, dz = z - g_arena.lamps[i].z;
        w += expf(-(dx * dx + dz * dz) * 0.3f);
    }
    return color_lerp(c, rgb(255, 230, 184), minf(w, 1) * 0.95f);
}

// slabs between an inner edge a..b and an outer edge c..d; u runs along the course, v across it
static void slab_course(V3 a, V3 b, V3 c, V3 d, int nu, int nv) {
    u16 first = mb_count();
    float len = v3_dist(a, b), ox = a.x + a.z;
    for (int j = 0; j <= nv; j++)
        for (int i = 0; i <= nu; i++) {
            float u = (float)i / nu, v = (float)j / nv;
            V3 p = v3_lerp(v3_lerp(a, b, u), v3_lerp(c, d, u), v);
            mb_vert_uv(p, v3(0, 1, 0), lamplit(p.x, p.z, C_COPING), (ox + u * len) / 6.0f, v);
        }
    V3 up = v3(0, 1, 0), e0 = v3_scale(v3_sub(b, a), 1.0f / nu), e1 = v3_scale(v3_sub(c, a), 1.0f / nv);
    for (int j = 0; j < nv; j++)
        for (int i = 0; i < nu; i++) {
            u16 q = first + j * (nu + 1) + i;
            sk_quad_out(q, q + 1, q + nu + 2, q + nu + 1, a, v3_add(a, e0), v3_add(v3_add(a, e0), e1), up);
        }
}

// the exposed edge from a to b (at the bevel's top) facing n: a worn bevel that catches the low sun, then the lip
static void slab_edge(V3 a, V3 b, V3 n, bool plain) {
    int k = plain ? 1 : (int)(v3_dist(a, b) / 1.0f) + 1;
    V3 up = v3_norm(v3_add(n, v3(0, 1, 0)));
    for (int i = 0; i < k; i++) {
        V3 p = v3_lerp(a, b, (float)i / k), q = v3_lerp(a, b, (float)(i + 1) / k);
        V3 lo = v3_add(v3_scale(n, BEVEL), v3(0, -BEVEL, 0)), foot = v3_add(v3_scale(n, BEVEL), v3(0, -0.17f, 0));
        GXColor cp = lamplit(p.x, p.z, C_NOSING), cq = lamplit(q.x, q.z, C_NOSING), dk = rgb(150, 146, 138);
        V3 p1 = v3_add(p, lo), q1 = v3_add(q, lo), p2 = v3_add(p, foot), q2 = v3_add(q, foot);
        float u0 = (p.x + p.z) / 6.0f, u1 = (q.x + q.z) / 6.0f;
        sk_quad_out(mb_vert_uv(p, up, cp, u0, 0.3f), mb_vert_uv(q, up, cq, u1, 0.3f), mb_vert_uv(q1, up, cq, u1, 0.34f), mb_vert_uv(p1, up, cp, u0, 0.34f), p, q, q1, up);
        sk_quad_out(mb_vert_uv(p1, n, dk, u0, 0.4f), mb_vert_uv(q1, n, dk, u1, 0.4f), mb_vert_uv(q2, n, dk, u1, 0.5f), mb_vert_uv(p2, n, dk, u0, 0.5f), p1, q1, q2, n);
    }
}

static void quay_cap(void) {
    // the slab tops stop a bevel short of the lip. (xi, zi): straight runs, cut back to a and b by the fillets
    float in = LIP - BEVEL, xi = ARENA_HX - in, zi = ARENA_HZ - in, xo = ARENA_HX + WALL_T + LIP - BEVEL, zo = ARENA_HZ + WALL_T + LIP - BEVEL;
    float cut = FILLET * 1.41421f + in * 0.41421f, a = ARENA_HX - cut, b = ARENA_HZ - cut, y = WALL_TOP;
    for (int s = -1; s <= 1; s += 2) {
        V3 n = v3(0, 0, -s);
        slab_course(v3(-a, y, s * zi), v3(a, y, s * zi), v3(-a, y, s * zo), v3(a, y, s * zo), 32, 2);
        slab_edge(v3(-a, y, s * zi), v3(a, y, s * zi), n, false);
        slab_edge(v3(-xo, y, s * zo), v3(xo, y, s * zo), v3(0, 0, s), true);
        n = v3(-s, 0, 0);
        slab_course(v3(s * xi, y, -b), v3(s * xi, y, b), v3(s * xo, y, -b), v3(s * xo, y, b), 1, 1);
        slab_edge(v3(s * xi, y, -b), v3(s * xi, y, b), n, true);
        slab_edge(v3(s * xo, y, -zo), v3(s * xo, y, zo), v3(s, 0, 0), true);
        for (int t = -1; t <= 1; t += 2) {
            // the corner itself: one five-sided slab
            V3 c[5] = {v3(s * a, y, t * zi), v3(s * xi, y, t * b), v3(s * xo, y, t * b), v3(s * xo, y, t * zo), v3(s * a, y, t * zo)};
            u16 i[5];
            for (int k = 0; k < 5; k++) i[k] = mb_vert_uv(c[k], v3(0, 1, 0), lamplit(c[k].x, c[k].z, C_COPING), c[k].x / 6.0f, c[k].z / 1.44f);
            for (int k = 1; k < 4; k++) {
                if (s * t > 0) mb_tri(i[0], i[k + 1], i[k]);
                else mb_tri(i[0], i[k], i[k + 1]);
            }
            slab_edge(c[0], c[1], v3(-s * 0.70711f, 0, -t * 0.70711f), true);
        }
    }
}

static void jetty_cap(const Obstacle* o) {
    float in = LIP - BEVEL, x0 = o->x - o->hx - in, x1 = o->x + o->hx + in, z0 = o->z - o->hz - in, z1 = o->z + o->hz + in, y = WALL_TOP;
    // where it meets the quay the course simply butts up against the ring
    float quay = ARENA_HZ - LIP;
    bool far = z0 < -quay, near = z1 > quay;
    if (far) z0 = -quay;
    if (near) z1 = quay;
    slab_course(v3(x0, y, z0), v3(x0, y, z1), v3(x1, y, z0), v3(x1, y, z1), 8, 4);
    slab_edge(v3(x0, y, z0), v3(x0, y, z1), v3(-1, 0, 0), false);
    slab_edge(v3(x1, y, z0), v3(x1, y, z1), v3(1, 0, 0), false);
    if (!far) slab_edge(v3(x0, y, z0), v3(x1, y, z0), v3(0, 0, -1), false);
    if (!near) slab_edge(v3(x0, y, z1), v3(x1, y, z1), v3(0, 0, 1), false);
}

// weed and slime at the tide line: a ragged skirt along every face the water touches
static void weed_skirt(const Obstacle* o) {
    float ex[2] = {o->c, o->s}, ez[2] = {-o->s, o->c};
    for (int f = 0; f < 4; f++) {
        float sg = (f & 1) ? -1.0f : 1.0f;
        bool xf = f < 2;
        float nx = (xf ? ex[0] : ex[1]) * sg, nz = (xf ? ez[0] : ez[1]) * sg;
        float tx = xf ? ex[1] : ex[0], tz = xf ? ez[1] : ez[0];
        float hn = xf ? o->hx : o->hz, ht = xf ? o->hz : o->hx;
        float cx = o->x + nx * hn, cz = o->z + nz * hn;
        if (arena_point_solid(cx + nx * 0.3f, cz + nz * 0.3f, 0)) continue;
        int n = (int)(ht * 2 / 0.4f) + 1;
        u16 base = mb_count();
        for (int k = 0; k <= n; k++) {
            float t = -ht + 2 * ht * k / n;
            float px = cx + tx * t + nx * 0.016f, pz = cz + tz * t + nz * 0.016f;
            float top = 0.1f + 0.1f * sk_noise(px * 2.1f + pz * 1.3f, 0.5f, 64, 4) + 0.03f * (sk_hash((int)(px * 7), (int)(pz * 7)) - 0.5f);
            mb_vert(v3(px, -0.12f, pz), v3(nx, 0, nz), rgb(34, 42, 30));
            mb_vert(v3(px, top, pz), v3(nx, 0.2f, nz), rgb(74, 82, 50));
        }
        for (int k = 0; k < n; k++) {
            u16 a = base + k * 2;
            // wind toward the face normal
            float cr = tx * nz - tz * nx;
            if (cr > 0) mb_quad(a, a + 2, a + 3, a + 1);
            else mb_quad(a, a + 1, a + 3, a + 2);
        }
    }
}

static void bollard(float x, float z) {
    float y = WALL_TOP;
    sk_cyl(v3(x, y, z), 0.13f, 0.30f, 10, C_IRON, false);
    Mtx m;
    sk_trs(m, v3(x, y + 0.30f, z), v3(0, 0, 0), v3(0.19f, 0.09f, 0.19f));
    mb_hemisphere(m, 10, 2, C_IRON);
}

static void ladder(float x, float z, float nx, float nz) {
    // two stiles and rungs down the wall face into the water
    float sx = -nz, sz = nx;
    for (int s = -1; s <= 1; s += 2) {
        V3 a = v3(x + sx * s * 0.22f + nx * 0.09f, WALL_TOP + 0.35f, z + sz * s * 0.22f + nz * 0.09f);
        V3 b = v3(a.x, -0.8f, a.z);
        sk_beam(a, b, 0.05f, 0.05f, C_IRON);
    }
    for (int k = 0; k < 4; k++) {
        float y = WALL_TOP - 0.15f - k * 0.3f;
        V3 a = v3(x - sx * 0.22f + nx * 0.09f, y, z - sz * 0.22f + nz * 0.09f), b = v3(x + sx * 0.22f + nx * 0.09f, y, z + sz * 0.22f + nz * 0.09f);
        sk_beam(a, b, 0.035f, 0.035f, C_IRON);
    }
}

static void lamp_post(V3 p) {
    float base = WALL_TOP;
    sk_cyl(v3(p.x, base, p.z), 0.16f, 0.22f, 10, C_IRON, true);
    sk_cyl(v3(p.x, base + 0.22f, p.z), 0.07f, p.y - base - 0.55f, 8, C_IRON, false);
    // lantern: cap, glass cage frame, finial
    float y = p.y - 0.36f;
    sk_box(v3(p.x, y - 0.02f, p.z), v3(0.30f, 0.05f, 0.30f), v3(0, 0, 0), C_IRON);
    for (int k = 0; k < 4; k++) {
        float ax = (k & 1) ? 0.13f : -0.13f, az = (k & 2) ? 0.13f : -0.13f;
        sk_beam(v3(p.x + ax, y, p.z + az), v3(p.x + ax, y + 0.38f, p.z + az), 0.03f, 0.03f, C_IRON);
    }
    Mtx m;
    sk_trs(m, v3(p.x, y + 0.38f, p.z), v3(0, PI_F * 0.25f, 0), v3(0.27f, 0.16f, 0.27f));
    mb_cone(m, 4, true, C_IRON);
    sk_trs(m, v3(p.x, y + 0.56f, p.z), v3(0, 0, 0), v3(0.04f, 0.04f, 0.04f));
    mb_sphere(m, 6, 4, C_IRON);
}

static void lamp_glass(V3 p) {
    float y = p.y - 0.36f;
    sk_box(v3(p.x, y + 0.19f, p.z), v3(0.23f, 0.34f, 0.23f), v3(0, 0, 0), rgb(255, 214, 150));
}

static void tyre(float x, float y, float z, float yaw) {
    Mtx m;
    sk_trs(m, v3(x, y, z), v3(PI_F * 0.5f, yaw, 0), v3(1, 1, 1));
    mb_torus(m, 0.24f, 0.09f, 8, 4, C_RUBBER);
}

static void build_pontoon_deck(float hx, float hz) {
    // planked deck with edge timbers and cleats; local frame, y = 0 at the waterline
    sk_box_uv(v3(0, 0.23f, 0), v3(hx * 2 - 0.12f, 0.08f, hz * 2 - 0.12f), v3(0, 0, 0), C_TEAK, 1.6f);
    for (int s = -1; s <= 1; s += 2) {
        sk_box_uv(v3(0, 0.2f, s * (hz - 0.06f)), v3(hx * 2, 0.16f, 0.12f), v3(0, 0, 0), C_TEAK_D, 1.2f);
        sk_box_uv(v3(s * (hx - 0.06f), 0.2f, 0), v3(0.12f, 0.16f, hz * 2), v3(0, 0, 0), C_TEAK_D, 1.2f);
    }
}

static void build_pontoon_floats(float hx, float hz) {
    for (int k = -2; k <= 2; k++) {
        Mtx m;
        sk_trs(m, v3(k * (hx - 0.5f) * 0.5f, 0.02f, 0), v3(PI_F * 0.5f, 0, 0), v3(0.3f, hz * 1.7f, 0.18f));
        sk_trs(m, v3(k * (hx - 0.5f) * 0.5f, 0.0f, -hz * 0.85f), v3(PI_F * 0.5f, 0, 0), v3(0.32f, hz * 1.7f, 0.22f));
        mb_cylinder(m, 6, true, C_FLOAT);
    }
    for (int k = -1; k <= 1; k += 2) {
        Mtx m;
        sk_trs(m, v3(k * (hx * 0.55f), 0.32f, hz - 0.12f), v3(0, 0, 0), v3(0.18f, 0.05f, 0.06f));
        mb_rounded_box(m, v3(1, 1, 1), 0.3f, 2, C_IRON);
        sk_trs(m, v3(k * (hx * 0.55f), 0.32f, -hz + 0.12f), v3(0, 0, 0), v3(0.18f, 0.05f, 0.06f));
        mb_rounded_box(m, v3(1, 1, 1), 0.3f, 2, C_IRON);
    }
}

static void barrel(V3 c, float tilt, float yaw) {
    // a bulged stave barrel lathed in rings, lying half-awash
    Mtx base;
    sk_trs(base, c, v3(tilt, yaw, 0), v3(1, 1, 1));
    int seg = 10, rings = 5;
    float H = 0.78f;
    u16 first = mb_count();
    for (int r = 0; r <= rings; r++) {
        float v = (float)r / rings, y = (v - 0.5f) * H;
        float rad = 0.25f + 0.05f * sinf(v * PI_F);
        for (int s = 0; s <= seg; s++) {
            float a = (float)s / seg * TAU_F;
            V3 p = mtx_apply(base, v3(cosf(a) * rad, y, sinf(a) * rad));
            V3 n = mtx_apply_dir(base, v3_norm(v3(cosf(a), -0.2f * cosf(v * PI_F), sinf(a))));
            bool hoop = fabsf(v - 0.17f) < 0.06f || fabsf(v - 0.83f) < 0.06f;
            mb_vert_uv(p, n, hoop ? rgb(64, 62, 60) : rgb(122, 96, 72), (float)s / seg * 1.5f, v * 0.8f);
        }
    }
    for (int r = 0; r < rings; r++)
        for (int s = 0; s < seg; s++) {
            u16 a = first + r * (seg + 1) + s, b = a + 1, c2 = a + seg + 1, d = c2 + 1;
            mb_quad(a, c2, d, b);
        }
    for (int e = -1; e <= 1; e += 2) {
        Mtx m;
        sk_trs(m, v3(0, e * H * 0.5f, 0), v3(e < 0 ? PI_F : 0, 0, 0), v3(0.25f, 1, 0.25f));
        Mtx w;
        mtx_mul(w, base, m);
        mb_disc(w, 12, rgb(110, 86, 64));
    }
}

static void crate(V3 c, float s, float yaw, float tilt) {
    sk_box_uv(c, v3(s, s, s), v3(tilt, yaw, 0), rgb(146, 126, 100), 0.55f);
    // corner battens
    for (int k = 0; k < 4; k++) {
        float ax = (k & 1) ? 0.5f : -0.5f, az = (k & 2) ? 0.5f : -0.5f;
        Mtx m;
        sk_trs(m, c, v3(tilt, yaw, 0), v3(1, 1, 1));
        V3 p = mtx_apply(m, v3(ax * s, 0, az * s));
        sk_box_uv(p, v3(s * 0.12f, s * 1.02f, s * 0.12f), v3(tilt, yaw, 0), rgb(104, 86, 66), 0.55f);
    }
}

void arena_meshes_build(void) {
    Arena* a = &g_arena;
    mb_begin(0);
    for (int i = 0; i < a->nobs; i++) {
        Obstacle* o = &a->obs[i];
        if (o->kind == OB_WALL || o->kind == OB_JETTY) masonry(o);
    }
    s_m_stone = mb_end();
    bake_wet(s_m_stone);
    mb_begin(0);
    for (int i = 0; i < a->nobs; i++) {
        Obstacle* o = &a->obs[i];
        if (o->kind == OB_WALL || o->kind == OB_JETTY) weed_skirt(o);
    }
    s_m_weed = mb_end();

    mb_begin(0);
    quay_cap();
    for (int i = 0; i < a->nobs; i++)
        if (a->obs[i].kind == OB_JETTY) jetty_cap(&a->obs[i]);
    s_m_coping = mb_end();

    mb_begin(0);
    float hx = ARENA_HX, hz = ARENA_HZ, t = WALL_T;
    for (int k = -3; k <= 3; k++) {
        if (k == 0) continue;
        bollard(k * 3.9f, -hz - t * 0.5f + 0.1f);
        bollard(k * 3.9f, hz + t * 0.5f - 0.1f);
    }
    for (int k = -1; k <= 1; k += 2) {
        bollard(-hx - t * 0.5f, k * 4.2f);
        bollard(hx + t * 0.5f, k * 4.2f);
    }
    ladder(-5.6f, -hz - 0.02f, 0, 1);
    ladder(5.6f, hz + 0.02f, 0, -1);
    ladder(-hx - 0.02f, 0.4f, 1, 0);
    ladder(hx + 0.02f, -0.4f, -1, 0);
    for (int i = 0; i < a->nlamps; i++) lamp_post(a->lamps[i]);
    s_m_iron = mb_end();

    mb_begin(0);
    for (int i = 0; i < a->nlamps; i++) lamp_glass(a->lamps[i]);
    s_m_glass = mb_end();

    mb_begin(0);
    // tyre fenders along the jetties and under the ladders
    for (int i = 0; i < a->nobs; i++) {
        Obstacle* o = &a->obs[i];
        if (o->kind != OB_JETTY) continue;
        for (int s = -1; s <= 1; s += 2)
            for (int k = 0; k < 2; k++) tyre(o->x + s * (o->hx + 0.08f), 0.42f, o->z - 0.6f + k * 1.2f, PI_F * 0.5f);
    }
    s_m_tyres = mb_end();

    float phx = PONTOON_HX, phz = 0.55f;
    mb_begin(0);
    build_pontoon_deck(phx, phz);
    s_m_deck = mb_end();
    mb_begin(0);
    build_pontoon_floats(phx, phz);
    s_m_floats = mb_end();

    mb_begin(0);
    for (int i = 0; i < a->nobs; i++) {
        Obstacle* o = &a->obs[i];
        if (o->kind == OB_PONTOON) {
            // piles hold the pontoon at each end
            for (int s = -1; s <= 1; s += 2) {
                float px = o->x + s * (phx + 0.22f), pz = o->z;
                sk_cyl(v3(px, -1.2f, pz), 0.2f, 2.9f, 14, C_PILE, true);
                sk_cyl(v3(px, 1.62f, pz), 0.22f, 0.08f, 14, rgb(70, 60, 52), true);
            }
        } else if (o->kind == OB_BOOM) {
            // the hinge pile the boom swings on
            sk_cyl(v3(o->px, -1.2f, o->pz), 0.24f, 2.7f, 14, C_PILE, true);
            Mtx m;
            sk_trs(m, v3(o->px, 0.35f, o->pz), v3(0, 0, 0), v3(1, 1, 1));
            mb_torus(m, 0.27f, 0.05f, 14, 4, C_IRON);
        } else if (o->kind == OB_POST) {
            sk_cyl(v3(o->x, -1.2f, o->z), o->r, 3.0f, 14, C_PILE, true);
            Mtx m;
            sk_trs(m, v3(o->x, 0.9f, o->z), v3(0, 0, 0), v3(1, 1, 1));
            mb_torus(m, o->r + 0.03f, 0.045f, 12, 5, rgb(196, 176, 130));
        }
    }
    s_m_piles = mb_end();

    // two logs chained end to end with iron straps, centered on the obstacle
    mb_begin(0);
    for (int k = 0; k < 2; k++) {
        Mtx m;
        float cx = -1.15f + k * 2.3f;
        sk_trs(m, v3(cx - 1.1f, 0.06f, 0), v3(0, 0, -PI_F * 0.5f), v3(0.2f - k * 0.015f, 2.2f, 0.2f));
        mb_cylinder(m, 8, true, rgb(118, 92, 70));
        for (int st = -1; st <= 1; st += 2) {
            sk_trs(m, v3(cx + st * 0.75f, 0.06f, 0), v3(0, 0, PI_F * 0.5f), v3(1, 1, 1));
            mb_torus(m, 0.21f, 0.025f, 8, 3, C_IRON);
        }
    }
    s_m_boom = mb_end();

    mb_begin(0);
    crate(v3(-0.22f, 0.22f, 0.05f), 0.62f, 0.1f, 0);
    crate(v3(0.34f, 0.2f, -0.18f), 0.56f, -0.25f, 0);
    crate(v3(0.05f, 0.75f, -0.02f), 0.5f, 0.4f, 0);
    s_m_crates = mb_end();
    mb_begin(0);
    barrel(v3(-0.25f, 0.12f, 0.1f), PI_F * 0.5f, 0.3f);
    barrel(v3(0.3f, 0.12f, -0.2f), PI_F * 0.5f, 1.9f);
    barrel(v3(0.05f, 0.25f, 0.35f), 0.15f, 0.0f);
    s_m_barrels = mb_end();
    test_log("skiff arena tris: stone=%u coping=%u iron=%u tyres=%u deck=%u floats=%u piles=%u crates=%u barrels=%u", (unsigned)s_m_stone->ntris,
             (unsigned)s_m_coping->ntris, (unsigned)s_m_iron->ntris, (unsigned)s_m_tyres->ntris, (unsigned)s_m_deck->ntris, (unsigned)s_m_floats->ntris,
             (unsigned)s_m_piles->ntris, (unsigned)s_m_crates->ntris, (unsigned)s_m_barrels->ntris);
}

void arena_meshes_free(void) {
    mesh_free(s_m_stone);
    mesh_free(s_m_coping);
    mesh_free(s_m_iron);
    mesh_free(s_m_deck);
    mesh_free(s_m_floats);
    mesh_free(s_m_piles);
    mesh_free(s_m_glass);
    mesh_free(s_m_tyres);
    mesh_free(s_m_crates);
    mesh_free(s_m_barrels);
    mesh_free(s_m_weed);
    mesh_free(s_m_boom);
    s_m_weed = s_m_boom = NULL;
    s_m_stone = s_m_coping = s_m_iron = s_m_deck = s_m_floats = s_m_piles = s_m_glass = s_m_tyres = s_m_crates = s_m_barrels = NULL;
}

static float s_boom_k = -1;   // how far the booms have swung, 0..1

void arena_draw_basin(void) {
    Mtx m;
    mtx_trs(m, g_org, 0, v3(1, 1, 1));
    sk_draw(s_m_stone, m, &g_tx_stone, WHITE);
    sk_draw(s_m_coping, m, &g_tx_coping, WHITE);
}

void arena_draw(float t) {
    Mtx m;
    mtx_trs(m, g_org, 0, v3(1, 1, 1));
    gfx_gloss(0.6f);
    gfx_cull(GX_CULL_NONE);
    gfx_draw(s_m_weed, m, WHITE);
    gfx_cull(GX_CULL_BACK);
    gfx_gloss(0.0f);
    sk_draw(s_m_iron, m, NULL, WHITE);
    sk_draw(s_m_tyres, m, NULL, WHITE);
    sk_draw(s_m_piles, m, &g_tx_wood, WHITE);
    gfx_draw_unlit(s_m_glass, m, WHITE);
    for (int i = 0; i < g_arena.nobs; i++) {
        Obstacle* o = &g_arena.obs[i];
        if (o->kind == OB_PONTOON) {
            float bob = 0.035f * sinf(t * 1.1f + o->x);
            Mtx p;
            sk_trs(p, to_world(o->x, bob, o->z), v3(0.006f * sinf(t * 0.9f + o->z), o->yaw, 0.01f * sinf(t * 1.3f + o->x)), v3(1, 1, 1));
            sk_draw(s_m_deck, p, &g_tx_wood, WHITE);
            sk_draw(s_m_floats, p, NULL, WHITE);
        } else if (o->kind == OB_HULL) {
            boat_draw_moored(o->x, o->z, o->yaw, t);
        } else if (o->kind == OB_BOOM) {
            Mtx p;
            // they wait on top of the jetty and come down into the water as soon as they are off the stone
            float in = g_arena.boom_at > 0 ? smoothstep(0.3f, 0.6f, s_boom_k) : 1;
            sk_trs(p, to_world(o->x, lerpf(WALL_TOP + 0.16f, water_level(o->x, o->z) * 0.7f, in), o->z), v3(0, o->yaw, 0.03f * in * sinf(t * 1.1f)), v3(1, 1, 1));
            sk_draw(s_m_boom, p, &g_tx_wood, WHITE);
        } else if ((o->kind == OB_CRATES || o->kind == OB_BARRELS) && o->alive) {
            float bob = water_level(o->x, o->z) * 0.9f + 0.02f * sinf(t * 1.5f + o->x * 0.7f) - 0.03f;
            float wob = o->hit_t > 0 ? sinf(o->hit_t * 40) * 0.08f * o->hit_t : 0;
            Mtx p;
            sk_trs(p, to_world(o->x, bob, o->z), v3(0.04f * sinf(t * 1.2f + o->z) + wob, o->yaw, 0.05f * sinf(t * 1.7f + o->x)), v3(1, 1, 1));
            sk_draw(o->kind == OB_CRATES ? s_m_crates : s_m_barrels, p, &g_tx_wood, WHITE);
        }
    }
}

// lantern halos. the light they throw is shaded into the slabs and the water themselves
void arena_draw_glows(float t) {
    gfx_blend(BLEND_ADD);
    gfx_depth(true, false);
    gfx_quads_begin(&g_tex_dot, g_arena.nlamps * 2);
    for (int i = 0; i < g_arena.nlamps; i++) {
        V3 p = g_arena.lamps[i], g = to_world(p.x, p.y - 0.17f, p.z);
        float fl = 0.92f + 0.08f * sinf(t * 7.3f + i * 2.1f);
        gfx_quad(g, 2.4f * fl, 2.4f * fl, 0, rgba(255, 168, 90, 74));
        gfx_quad(g, 0.8f, 0.8f, 0, rgba(255, 226, 170, 170));
    }
    gfx_quads_end();
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

// the booms hang off their hinge along the jetty until the round clock reaches boom_at, then
// swing across over three seconds
bool arena_booms_update(float clock) {
    Arena* a = &g_arena;
    float k = a->boom_at > 0 ? ease_in_out(saturate((clock - a->boom_at) / 3.0f)) : 0;
    bool started = s_boom_k <= 0 && k > 0;
    s_boom_k = k;
    for (int i = 0; i < a->nobs; i++) {
        Obstacle* o = &a->obs[i];
        if (o->kind != OB_BOOM) continue;
        float yaw = lerpf(o->yaw0, o->yaw1, k);
        o->yaw = yaw;
        o->c = cosf(yaw);
        o->s = sinf(yaw);
        // local +x of the box runs from the hinge out along the boom
        o->x = o->px + o->c * (o->hx + 0.25f);
        o->z = o->pz - o->s * (o->hx + 0.25f);
    }
    return started;
}
