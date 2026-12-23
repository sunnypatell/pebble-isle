// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// island life: people, boats and animals going about their day, inside a fixed budget
#include "world_life.h"
#include "world_internal.h"
#include "world_clutter.h"
#include "pebs_internal.h"
#include "crowd.h"
#include "app.h"
#include "audio.h"
#include "mem.h"
#include "test.h"

#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <stdlib.h>

// ================================================================ tuning

#define MAX_NODES 460
#define MAX_SEATS 200
#define MAX_AG 240
#define MAX_LOOK 22
#define MAX_OBS 280
#define MAX_SOLID 760
#define GRID_N 24
#define GRID_CELL 7.0f
#define GRID_X0 (-84.0f)

// per world_detail level
static const u32 BUDGET_T[3] = {10000, 4000, 1400};
// the whole frame stays under the console budget: life takes what the scene leaves, dropping at
// once when a heavy game needs the room and coming back slowly so figures never flicker
#define FRAME_TRI_CAP 52000.0f
static float s_room = 8000, s_scene;
static u32 s_room_frame = 0xfffffff0u, s_life_acc, s_life_prev, s_world_mark, s_world_view[4];
static int s_room_age;                   // frames this scene has been drawn
static int s_view, s_nview = 1;
static const int BUDGET_D[3] = {240, 90, 30};
static const int REAL_N[3] = {10, 5, 2};         // real pebs per view
// estimated cpu per view for real pebs (ms) and what each lod costs: never a stopwatch, or a busy frame thins the crowd
static const float REAL_MS[3] = {0.5f, 0.21f, 0.065f};
static const float PEB_MS[3] = {0.085f, 0.06f, 0.034f};
// detail follows how tall a person stands on screen, in ui pixels: distance alone is wrong for a narrow lens
#define PX_FULL 140.0f
#define PX_REAL 40.0f
#define PX_FIGA 17.0f
#define PX_FIGB 5.0f
#define PX_DOT 2.6f
#define PX_KEEP 0.86f              // whoever has a level keeps it a little below its threshold
// cpu per view for re-posing figures (ms): past it, figures that kept their slot keep last frame's pose
static const float FIG_MS[3] = {0.12f, 0.08f, 0.05f};
// real character cost per lod without clothes, hair and hat (lab-measured, with a margin)
static const u16 PEB_BASE_T[3] = {1900, 480, 200};
static const u8 PEB_BASE_D[3] = {14, 12, 10};

#define TM (1 << TIME_MORNING)
#define TD (1 << TIME_DAY)
#define TG (1 << TIME_GOLDEN)
#define TS (1 << TIME_SUNSET)
#define TN (1 << TIME_NIGHT)
#define TOD_ALL 0x1f

// ================================================================ types

typedef struct {
    float x, y, z, hw;     // hw: half width a walker may drift off the centre line
    u8 nn, flags, area, pad;
    u16 nb[5];
    float vyaw;            // view nodes: which way the view is
} Node;
enum { NF_DECK = 1, NF_VIEW = 2, NF_SHORE = 4 };

typedef struct { float x, z, r; } Obs;
// anything solid on the island, as an oriented box (circles have c = 1, s = 0, hx = hz = r)
typedef struct { float x, z, hx, hz, c, s, y0, y1; } Solid;

typedef struct {
    float x, y, z, yaw;
    u8 kind, area, used, pad;   // used: times of day already taken
} Seat;
enum { SK_BENCH, SK_CAFE, SK_LOUNGER, SK_TOWEL, SK_MYTOWEL, SK_VENDOR, SK_SHOPPER, SK_STAND, SK_BALCONY, SK_RAIL, SK_SWIM, SK_COUNT };

enum { AK_WALK, AK_FOLLOW, AK_SIT, AK_STAND, AK_JOG, AK_SWIM, AK_FISH, AK_LIE, AK_LOOK, AK_CREW };
enum { ST_GO, ST_PAUSE };
enum { AREA_PLAZA, AREA_TOWN, AREA_BEACH, AREA_PROM, AREA_PIER, AREA_MARINA, AREA_SHORE, AREA_TRAIL, AREA_SEA, AREA_COUNT };
enum { CARRY_NONE, CARRY_LANTERN, CARRY_ROD };
enum { RE_NONE, RE_CHEER, RE_GASP, RE_APPLAUSE };

typedef struct {
    u8 kind, st, tod, area;
    u8 tier, lod, seen, hide;
    u8 carry, react, shadow, look_on;
    u8 was_real, kept, pad2[2];  // drawn as a real character last frame; still in last frame's figure slot
    s16 sk;                // this frame's cached skeleton, -1 none
    s16 fslot;             // figure slot last frame: near slots first, then far (-1 none)
    u8 fig, hair, aside, want;   // near figure last frame; hair to draw: 0 none, 1 short, 2 long
    float tall, dist;      // height on screen and distance in this view
    float idle_look, turn; // where someone at rest glances; how fast they are turning on the spot (rad/s)
    float gest_k;          // how far into a gesture (cheer, wave) a figure's arms are
    u8 gest, pad4[3];
    u16 cost_t[3];         // triangles and draws as a real character, per lod
    u8 cost_d[3];
    s16 partner, seat;
    u16 from, to;
    float x, y, z, yaw;
    float speed, cruise, lane, dodge, timer, t, phase;
    float look_x, look_y, wave_t, wave_cd, shade, face_yaw;
    float px, pz;          // pause or swim spot
    float lean, lean_want, react_t, react_delay;
    float stuck;           // seconds held up behind someone slower
    PebFace face;
    Peb peb;
    Build b;
    GXColor col[8];        // figure colours by role
} Agent;
enum { R_SHIRT, R_PANTS, R_SKIN, R_HAIR, R_SHOES, R_EYE, R_ARM, R_SHIN, R_COUNT };

// a pose as joint positions in world space: drives the figure meshes and the cast shadows
typedef struct {
    V3 hip[2], knee[2], ank[2], toe[2];
    V3 sh[2], el[2], hand[2];
    V3 pelvis, chest, head;
    V3 right, up, fwd;
    float hs, hsx, wx, wz, lw;
} Skel;

// template vertices live in part space; a part maps to the world by an origin and three axes
typedef struct { V3 o, x, y, z, nu, na, nw; } PartT;
typedef struct {
    float (*p)[3];
    float (*n)[3];
    u8 *part, *role;
    u16* idx;
    int nv, nt, maxv, maxt;
    u16 run0[24], run1[24];    // vertex runs that share one part, filled on first use
    u8 runp[24], nrun;
} Tpl;

#define DYN_SLOTS 16
typedef struct {
    Mesh* m;
    int nslot, ntris;
    const Tpl* tpl[DYN_SLOTS];
    u16 vbase[DYN_SLOTS];
    s16 owner[DYN_SLOTS];
    u8 live[DYN_SLOTS], dirty;
    u16 dlo, dhi;          // written vertex range since the last flush
} Dyn;

typedef struct {
    Node node[MAX_NODES];
    Obs obs[MAX_OBS];
    Solid solid[MAX_SOLID];
    Seat seat[MAX_SEATS];
    Agent ag[MAX_AG];
    s16 cell_head[GRID_N * GRID_N];
    s16 cell_next[MAX_AG];
    s16 ocell_head[GRID_N * GRID_N];
    s16 ocell_next[MAX_OBS];
    u16 area_n0[AREA_COUNT], area_n1[AREA_COUNT];
    u16 vis[MAX_AG];
    float vd[MAX_AG];
} Life;

static Life* L;
static int s_nnode, s_nobs, s_nsolid, s_nseat, s_nag;
static bool s_ready;
static Rng s_rng = {0x51fe1u};
static u32 s_bytes;
static float s_clock;           // life's own clock (s)
static u32 s_frame;
static bool s_in_game;

static V3 s_eye;
static bool s_have_eye;
static V3 s_focus;
static float s_focus_r, s_focus_ground;
static bool s_focus_on, s_focus_placed, s_focus_crowd, s_focus_seen;
static int s_look0, s_nlook;    // onlooker pool
static Peb s_player[12];
static int s_nplayer;
static u32 s_tris, s_draws;
static float s_ms_upd, s_ms_draw, s_ms_real, s_ms_fig, s_ms_sh, s_ms_crit, s_ms_agents;
static float s_ms_frame_draw;   // every view drawn since the last update
static int s_undrawn;           // updates since the island was last drawn
static int s_nreal, s_nfa, s_nfb, s_ndot, s_nshadow;
static bool s_force_fig, s_lab_off;
static int s_cast_next;

static u32 hash2(u32 a, u32 b) {
    u32 h = a * 0x9e3779b1u ^ (b + 0x7f4a7c15u + (a << 6) + (a >> 2));
    h ^= h >> 15; h *= 0x2c1b3c6du; h ^= h >> 12;
    return h;
}

// atan2 and exponential smoothing for steering, far cheaper than libm (sinf and cosf already are)
static float fatan2(float y, float x) {
    float ax = fabsf(x), ay = fabsf(y), mx = maxf(ax, ay), mn = minf(ax, ay);
    if (mx < 1e-12f) return 0;
    float a = mn / mx, s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = PI_F - r;
    return y < 0 ? -r : r;
}
// 1 - e^(-rate * dt) to third order
static float apk(float rate, float dt) { float x = rate * dt; return x * (1 - x * (0.5f - x * 0.16666667f)); }
static float appr(float cur, float tgt, float rate, float dt) { return cur + (tgt - cur) * apk(rate, dt); }
static float appr_ang(float cur, float tgt, float rate, float dt) { return cur + wrap_pi(tgt - cur) * apk(rate, dt); }

static float ground_max(float x, float z, float r) {
    float h = world_island_height(x, z);
    for (int i = 0; i < 8; i++) h = maxf(h, world_island_height(x + sinf(TAU_F * i / 8) * r, z + cosf(TAU_F * i / 8) * r));
    return h;
}
static float ground_min(float x, float z, float r) {
    float h = world_island_height(x, z);
    for (int i = 0; i < 8; i++) h = minf(h, world_island_height(x + sinf(TAU_F * i / 8) * r, z + cosf(TAU_F * i / 8) * r));
    return h;
}

// local (lx along the yaw's right, lz along its facing) to world xz
static V3 local_pt(float x, float z, float yaw, float lx, float lz) {
    float c = cosf(yaw), s = sinf(yaw);
    return v3(x + lx * c + lz * s, 0, z - lx * s + lz * c);
}

static V3 ik2(V3 a, V3* t, float l1, float l2, V3 pole) {
    V3 d = v3_sub(*t, a);
    float len = v3_len(d), mx = (l1 + l2) * 0.999f;
    V3 dir = len > 1e-4f ? v3_scale(d, 1.0f / len) : v3(0, -1, 0);
    if (len > mx) { len = mx; *t = v3_add(a, v3_scale(dir, len)); }
    if (len < 1e-4f) len = 1e-4f;
    float x = (l1 * l1 - l2 * l2 + len * len) / (2 * len);
    float h = sqrtf(maxf(l1 * l1 - x * x, 0));
    V3 p = v3_sub(pole, v3_scale(dir, v3_dot(pole, dir)));
    float pl = v3_len(p);
    p = pl > 1e-4f ? v3_scale(p, 1.0f / pl) : v3(0, 0, 1);
    return v3_add(a, v3_add(v3_scale(dir, x), v3_scale(p, h)));
}

static int s_tod;
static bool tod_on(const Agent* a) { return (a->tod >> s_tod) & 1; }

// a game is running in one of the match scenes: its arena may reach past the guaranteed clearings
static bool in_game(void) {
    const Scene* s = app_scene();
    return s && s->name && (!strcmp(s->name, "match") || !strcmp(s->name, "devrun"));
}

// ================================================================ solids and obstacles

static void solid_add_box(float x, float z, float hx, float hz, float yaw, float y0, float y1) {
    if (s_nsolid >= MAX_SOLID) return;
    L->solid[s_nsolid++] = (Solid){x, z, hx, hz, cosf(yaw), sinf(yaw), y0, y1};
}

// a short list of the solids near one place, for many tests there (-1 count: use them all)
static s16 s_near_solid[160];
static int s_nnear_solid = -1;

// true when a circle of radius r at (x, z) overlaps anything solid between heights y0 and y1
static bool solid_hit(float x, float z, float r, float y0, float y1) {
    int n = s_nnear_solid >= 0 ? s_nnear_solid : s_nsolid;
    for (int k = 0; k < n; k++) {
        const Solid* s = &L->solid[s_nnear_solid >= 0 ? s_near_solid[k] : k];
        if (s->y1 < y0 || s->y0 > y1) continue;
        float dx = x - s->x, dz = z - s->z, reach = s->hx + s->hz + r;
        if (fabsf(dx) > reach || fabsf(dz) > reach) continue;
        // into the box frame: local x along (c, -s), local z along (s, c)
        float lx = dx * s->c - dz * s->s, lz = dx * s->s + dz * s->c;
        float qx = maxf(fabsf(lx) - s->hx, 0), qz = maxf(fabsf(lz) - s->hz, 0);
        if (qx * qx + qz * qz < r * r) return true;
    }
    return false;
}

static void obs_add(float x, float z, float r) {
    if (s_nobs < MAX_OBS) L->obs[s_nobs++] = (Obs){x, z, r};
}

// ================================================================ waypoint graph

static int node_find(float x, float z, float snap) {
    int best = -1;
    float bd = snap * snap;
    for (int i = 0; i < s_nnode; i++) {
        float dx = L->node[i].x - x, dz = L->node[i].z - z, d = dx * dx + dz * dz;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

static int node_add(float x, float z, float y, float hw, u8 flags, u8 area) {
    if (s_nnode >= MAX_NODES) return s_nnode - 1;
    Node* n = &L->node[s_nnode];
    n->x = x; n->z = z; n->hw = hw; n->flags = flags; n->area = area; n->nn = 0;
    n->y = (flags & NF_DECK) ? y : world_island_height(x, z);
    return s_nnode++;
}

static void link(int a, int b) {
    if (a == b || a < 0 || b < 0) return;
    Node *na = &L->node[a], *nb = &L->node[b];
    for (int i = 0; i < na->nn; i++) if (na->nb[i] == b) return;
    if (na->nn < 5 && nb->nn < 5) { na->nb[na->nn++] = (u16)b; nb->nb[nb->nn++] = (u16)a; }
}

// y0 < -50 follows the ground, otherwise a deck height lerped from y0 to y1
static void path(const float* p, int n, float step, float hw, u8 area, float y0, float y1, u8 flags) {
    float total = 0;
    for (int i = 0; i + 1 < n; i++) total += sqrtf((p[i * 2 + 2] - p[i * 2]) * (p[i * 2 + 2] - p[i * 2]) + (p[i * 2 + 3] - p[i * 2 + 1]) * (p[i * 2 + 3] - p[i * 2 + 1]));
    int prev = -1;
    float acc = 0;
    for (int i = 0; i + 1 < n; i++) {
        float ax = p[i * 2], az = p[i * 2 + 1], bx = p[i * 2 + 2], bz = p[i * 2 + 3];
        float len = sqrtf((bx - ax) * (bx - ax) + (bz - az) * (bz - az));
        int k = (int)maxf(1, len / step + 0.5f);
        for (int s = (i == 0 ? 0 : 1); s <= k; s++) {
            float t = (float)s / k, x = lerpf(ax, bx, t), z = lerpf(az, bz, t);
            float u = total > 0 ? (acc + len * t) / total : 0;
            bool end = (i == 0 && s == 0) || (i == n - 2 && s == k);
            int id = end ? node_find(x, z, 1.5f) : -1;
            if (id < 0) id = node_add(x, z, lerpf(y0, y1, u), hw, (u8)((y0 > -50 ? NF_DECK : 0) | flags), area);
            link(prev, id);
            prev = id;
        }
        acc += len;
    }
}

static void ring(V3 c, float r, int n, float hw, u8 area) {
    int first = -1, prev = -1;
    for (int i = 0; i < n; i++) {
        float a = TAU_F * i / n;
        int id = node_add(c.x + sinf(a) * r, c.z + cosf(a) * r, 0, hw, 0, area);
        if (first < 0) first = id;
        link(prev, id);
        prev = id;
    }
    link(prev, first);
}

static void mark_view(float x, float z, float yaw) {
    int i = node_find(x, z, 2.5f);
    if (i >= 0) { L->node[i].flags |= NF_VIEW; L->node[i].vyaw = yaw; }
}

// which way from (x, z) the open water is: the direction with the deepest sea within a few metres
static float sea_yaw(float x, float z, float reach) {
    float best = 1e9f, yaw = 0;
    for (int i = 0; i < 16; i++) {
        float a = TAU_F * i / 16, h = 0;
        for (int k = 1; k <= 3; k++) h += world_island_height(x + sinf(a) * reach * k / 3, z + cosf(a) * reach * k / 3);
        if (h < best) { best = h; yaw = a; }
    }
    return yaw;
}

// the wet sand round the lagoon side of the beach: the joggers' morning line
static void build_shore(void) {
    V3 B = g_spot[SPOT_BEACH];
    float pts[80], best[80];
    int n = 0, nb = 0;
    for (int k = 0; k <= 36; k++) {
        float a = lerpf(3.05f, 0.95f, k / 36.0f), sx = sinf(a), sz = cosf(a), hit = -1;
        for (float d = 9; d < 32; d += 0.2f)
            if (world_island_height(B.x + sx * d, B.z + sz * d) < 0.1f) { hit = d; break; }
        float rd = hit - 1.3f, x = B.x + sx * rd, z = B.z + sz * rd;
        bool ok = hit > 0 && rd > g_spot_r[SPOT_BEACH] + 1.2f && rd < 24 && !wt_in_clearing(x, z, 0.3f) && world_island_height(x, z) > 0.15f;
        if (ok && n > 0) {
            float dx = x - pts[n * 2 - 2], dz = z - pts[n * 2 - 1];
            if (dx * dx + dz * dz > 5.5f * 5.5f) ok = false;
        }
        if (ok && n < 38) { pts[n * 2] = x; pts[n * 2 + 1] = z; n++; }
        if ((!ok || k == 36) && n) {
            if (n > nb) { memcpy(best, pts, sizeof(float) * 2 * n); nb = n; }
            n = 0;
        }
    }
    if (nb < 4) return;
    int first = s_nnode;
    path(best, nb, 2.4f, 0.45f, AREA_SHORE, -99, -99, NF_SHORE);
    int last = s_nnode - 1;
    // join both ends to the nearest walk so joggers can carry on
    for (int e = 0; e < 2; e++) {
        Node* en = &L->node[e ? last : first];
        int bi = -1;
        float bd = 7.5f * 7.5f;
        for (int i = 0; i < first; i++) {
            float dx = L->node[i].x - en->x, dz = L->node[i].z - en->z, d = dx * dx + dz * dz;
            if (d < bd && !(L->node[i].flags & NF_DECK) && L->node[i].nn < 5) { bd = d; bi = i; }
        }
        if (bi < 0) continue;
        // only when the straight line stays out of the beach clearing
        bool clear = true;
        for (int s = 1; s < 8; s++) {
            float t = s / 8.0f, x = lerpf(en->x, L->node[bi].x, t), z = lerpf(en->z, L->node[bi].z, t);
            if (v3_dist_xz(v3(x, 0, z), B) < g_spot_r[SPOT_BEACH] + 0.4f) clear = false;
        }
        if (clear) link(e ? last : first, bi);
    }
}

static void build_trail(void) {
    // the lighthouse trail from the beach, over the footbridge and up to the terrace gate
    static const float T[] = {4, 11, 5, 3, 6, -3, 9.5f, -10, 16, -20, 28, -29, 40, -35, 48.5f, -39.5f};
    V3 e0, e1;
    float rise;
    bool br = wb_bridge_span(&e0, &e1, &rise);
    V3 ab = v3(e1.x - e0.x, 0, e1.z - e0.z);
    int prev = -1, before = -1, after = -1;
    for (int i = 0; i + 1 < ARRAY_LEN(T) / 2; i++) {
        float ax = T[i * 2], az = T[i * 2 + 1], bx = T[i * 2 + 2], bz = T[i * 2 + 3];
        float len = sqrtf((bx - ax) * (bx - ax) + (bz - az) * (bz - az));
        int k = (int)(len / 3.2f + 0.5f);
        if (k < 1) k = 1;
        for (int s = (i == 0 ? 0 : 1); s <= k; s++) {
            float t = (float)s / k, x = lerpf(ax, bx, t), z = lerpf(az, bz, t);
            // on the span the walk follows the deck, so nobody wades the river
            if (br) {
                float u = ((x - e0.x) * ab.x + (z - e0.z) * ab.z) / v3_dot(ab, ab);
                V3 q = v3_add(e0, v3_scale(ab, saturate(u)));
                if (u > -0.15f && u < 1.15f && v3_dist_xz(q, v3(x, 0, z)) < 3.0f) {
                    if (before < 0) before = prev;
                    continue;
                }
                if (before >= 0 && after < 0) after = s_nnode;
            }
            int id = node_add(x, z, 0, 0.55f, 0, AREA_TRAIL);
            if (!(before >= 0 && after == id)) link(prev, id);
            prev = id;
        }
    }
    if (!br || before < 0 || after < 0) return;
    // deck nodes from the sample before the bridge to the one after it
    Node *nb0 = &L->node[before], *na0 = &L->node[after];
    bool flip = v3_dist_xz(v3(nb0->x, 0, nb0->z), e1) < v3_dist_xz(v3(nb0->x, 0, nb0->z), e0);
    int pd = before;
    for (int k = 0; k <= 6; k++) {
        float s = k / 6.0f;
        V3 p = wb_bridge_at(e0, e1, rise, flip ? 1 - s : s);
        int id = node_add(p.x, p.z, p.y, 0.3f, NF_DECK, AREA_TRAIL);
        link(pd, id);
        pd = id;
    }
    link(pd, after);
    (void)na0;
}

static void build_graph(void) {
    V3 P = g_spot[SPOT_PLAZA];
    // plaza: a walk around the rim of the paving, outside the guaranteed clearing
    L->area_n0[AREA_PLAZA] = (u16)s_nnode;
    ring(P, 14.85f, 36, 0.45f, AREA_PLAZA);
    L->area_n1[AREA_PLAZA] = (u16)s_nnode;
    // town: the street north to the marina quay and the road east down to the beach kiosk
    L->area_n0[AREA_TOWN] = (u16)s_nnode;
    {
        float g0 = 0.22f, g1 = 1.21f;
        const float r1[] = {P.x + sinf(g0) * 14.85f, P.z + cosf(g0) * 14.85f, -34.5f, 21.4f, -32, 28, -29.5f, 31.5f};
        path(r1, 4, 3.0f, 0.9f, AREA_TOWN, -99, -99, 0);
        const float r2[] = {P.x + sinf(g1) * 14.85f, P.z + cosf(g1) * 14.85f, -23.2f, 11.5f, -17, 15, -12.5f, 19.5f};
        path(r2, 4, 3.0f, 0.9f, AREA_TOWN, -99, -99, 0);
    }
    L->area_n1[AREA_TOWN] = (u16)s_nnode;
    // marina: along the quay top and out on the floating spine
    L->area_n0[AREA_MARINA] = (u16)s_nnode;
    {
        const float q[] = {-34.0f, 32.3f, -29.5f, 32.3f, -22.0f, 32.3f};
        path(q, 3, 2.5f, 0.5f, AREA_MARINA, 1.42f, 1.42f, 0);
        int a = node_find(-29.5f, 31.5f, 0.5f), b = node_find(-29.5f, 32.3f, 0.5f);
        link(a, b);
        const float sp[] = {-28.0f, 32.3f, -28.0f, 33.6f};
        path(sp, 2, 2.0f, 0.4f, AREA_MARINA, 1.42f, 0.52f, 0);
        const float sp2[] = {-28.0f, 33.6f, -28.0f, 47.0f};
        path(sp2, 2, 2.4f, 0.42f, AREA_MARINA, 0.52f, 0.52f, 0);
        mark_view(-28.0f, 47.0f, 0.0f);
        mark_view(-34.0f, 32.3f, 0.35f);
        mark_view(-22.0f, 32.3f, -0.35f);
    }
    L->area_n1[AREA_MARINA] = (u16)s_nnode;
    // beach: from the kiosk round the landward side of the beach clearing to the promenade
    L->area_n0[AREA_BEACH] = (u16)s_nnode;
    {
        const float b[] = {-12.5f, 19.5f, -10.8f, 27.0f, -8.2f, 32.2f, -3.0f, 36.4f, 3.0f, 37.4f, 9.0f, 35.8f, 14.0f, 31.0f};
        path(b, 7, 3.0f, 0.7f, AREA_BEACH, -99, -99, 0);
        mark_view(3.0f, 37.4f, 0.2f);
    }
    L->area_n1[AREA_BEACH] = (u16)s_nnode;
    // promenade: the shore trail from the beach to the pier steps
    L->area_n0[AREA_PROM] = (u16)s_nnode;
    {
        const float pr[] = {14.0f, 31.0f, 26.0f, 35.5f, 40.0f, 38.5f, 54.2f, 40.0f};
        path(pr, 4, 3.0f, 0.8f, AREA_PROM, -99, -99, 0);
        mark_view(26.0f, 35.5f, -2.2f);
        mark_view(40.0f, 38.5f, 2.9f);
    }
    L->area_n1[AREA_PROM] = (u16)s_nnode;
    // pier: up the steps, along the walkway and round the end deck outside its clearing
    L->area_n0[AREA_PIER] = (u16)s_nnode;
    {
        const float st[] = {54.2f, 40.0f, 56.3f, 40.0f};
        path(st, 2, 2.2f, 0.5f, AREA_PIER, world_island_height(54.2f, 40.0f), PIER_Y, 0);
        const float w[] = {56.3f, 40.0f, 70.6f, 40.0f};
        path(w, 2, 2.6f, 0.5f, AREA_PIER, PIER_Y, PIER_Y, 0);
        const float loop[] = {70.6f, 40.0f, 70.6f, 34.8f, 76.0f, 34.8f, 81.4f, 34.8f, 81.4f, 40.0f, 81.4f, 45.2f, 76.0f, 45.2f, 70.6f, 45.2f, 70.6f, 40.0f};
        path(loop, 9, 2.7f, 0.35f, AREA_PIER, PIER_Y, PIER_Y, 0);
        mark_view(81.4f, 40.0f, PI_F * 0.5f);
        mark_view(76.0f, 34.8f, PI_F);
        mark_view(76.0f, 45.2f, 0.0f);
    }
    L->area_n1[AREA_PIER] = (u16)s_nnode;
    L->area_n0[AREA_TRAIL] = (u16)s_nnode;
    build_trail();
    {
        // join the trail foot to the beach walk at the kiosk end, round the north of the beach
        const float j[] = {-12.5f, 19.5f, -9.0f, 14.5f, -3.0f, 11.6f, 4.0f, 11.0f};
        path(j, 4, 3.0f, 0.6f, AREA_TRAIL, -99, -99, 0);
        mark_view(48.5f, -39.5f, 2.6f);
    }
    L->area_n1[AREA_TRAIL] = (u16)s_nnode;
    L->area_n0[AREA_SHORE] = (u16)s_nnode;
    build_shore();
    L->area_n1[AREA_SHORE] = (u16)s_nnode;
}

static float graph_dist(float x, float z) {
    float best = 1e9f;
    for (int i = 0; i < s_nnode; i++) {
        Node* a = &L->node[i];
        for (int k = 0; k < a->nn; k++) {
            Node* b = &L->node[a->nb[k]];
            float ex = b->x - a->x, ez = b->z - a->z, l2 = ex * ex + ez * ez;
            float t = l2 > 0 ? saturate(((x - a->x) * ex + (z - a->z) * ez) / l2) : 0;
            float dx = a->x + ex * t - x, dz = a->z + ez * t - z;
            best = minf(best, dx * dx + dz * dz);
        }
    }
    return sqrtf(best);
}

// ================================================================ furniture and places

static int seat_add(float x, float y, float z, float yaw, u8 kind, u8 area) {
    if (s_nseat >= MAX_SEATS) return -1;
    L->seat[s_nseat] = (Seat){x, y, z, yaw, kind, area, 0, 0};
    return s_nseat++;
}

static u8 area_of(float x, float z) {
    if (v3_dist_xz(v3(x, 0, z), g_spot[SPOT_PLAZA]) < 22) return AREA_PLAZA;
    if (x < -20 && z > 30) return AREA_MARINA;
    if (x > 55) return AREA_PIER;
    if (x > 14) return AREA_PROM;
    if (x > -14) return AREA_BEACH;
    return AREA_TOWN;
}

static void find_furniture(void) {
    int max = 1400;
    WCaster* c = pi_alloc(sizeof(WCaster) * max, 8, "life casters");
    int n = wp_casters(c, max);
    V3 P = g_spot[SPOT_PLAZA];
    for (int i = 0; i < n; i++) {
        WCaster* o = &c[i];
        float x = o->c.x, z = o->c.z;
        // everything solid goes into the solid list for placing onlookers and people at rest
        if (o->kind == WC_BOX) solid_add_box(x, z, o->hx, o->hz, o->yaw, o->y0, o->y1);
        else if (o->kind == WC_CYLINDER) solid_add_box(x, z, o->r, o->r, 0, o->y0, o->y1);
        else if (o->r > 0.4f) solid_add_box(x, z, o->r * 0.35f, o->r * 0.35f, 0, o->c.y - o->ry, o->c.y + o->ry);
        if (o->kind == WC_BOX && fabsf(o->hx - 0.8f) < 0.01f && fabsf(o->hz - 0.25f) < 0.01f) {
            // bench: two places on the seat, facing local +z, sitting back against the rail
            float g = o->y0 - 0.4f;
            for (int s = -1; s <= 1; s += 2) {
                V3 q = local_pt(x, z, o->yaw, s * 0.4f, -0.13f);
                seat_add(q.x, g + 0.44f, q.z, o->yaw, SK_BENCH, area_of(x, z));
            }
            V3 a = local_pt(x, z, o->yaw, -0.5f, -0.05f), b = local_pt(x, z, o->yaw, 0.5f, -0.05f);
            obs_add(a.x, a.z, 0.4f);
            obs_add(b.x, b.z, 0.4f);
        } else if (o->kind == WC_BOX && fabsf(o->hx - 0.3f) < 0.01f && fabsf(o->hz - 0.75f) < 0.01f) {
            float g = o->y0 - 0.1f;
            V3 q = local_pt(x, z, o->yaw, 0, -0.27f);
            seat_add(q.x, g + 0.4f, q.z, o->yaw, SK_LOUNGER, area_of(x, z));
            obs_add(x, z, 0.75f);
        } else if (o->kind == WC_ELLIPSOID && fabsf(o->r - 1.1f) < 0.01f && fabsf(o->ry - 0.3f) < 0.01f) {
            // cafe table: two chairs either side, the sitters face the table
            float g = o->c.y - 2.1f, yaw = fatan2(x - P.x, z - P.z);
            for (int k = 0; k < 2; k++) {
                float a = yaw + k * PI_F + 0.5f;
                seat_add(x + sinf(a) * 0.74f, g + 0.43f, z + cosf(a) * 0.74f, a + PI_F, SK_CAFE, area_of(x, z));
            }
            obs_add(x, z, 1.1f);
        } else if (o->kind == WC_ELLIPSOID && fabsf(o->r - 1.25f) < 0.01f && fabsf(o->ry - 0.3f) < 0.01f) {
            // beach umbrella: a towel lies beside it
            float ux = x - 0.15f, uz = z - 0.1f;
            float tx = ux + 0.9f, tz = uz + 0.5f;
            seat_add(tx, world_island_height(tx, tz) + 0.03f, tz, sea_yaw(tx, tz, 8), SK_TOWEL, area_of(x, z));
            obs_add(ux, uz, 0.3f);
        } else if (o->kind == WC_BOX && fabsf(o->hx - 1.75f) < 0.01f && fabsf(o->hz - 1.2f) < 0.01f) {
            // market stall canopy: a vendor behind the counter, shoppers in front of it
            float gy = o->y0 - 2.3f;
            V3 v = local_pt(x, z, o->yaw, 0.3f, -0.2f), s = local_pt(x, z, o->yaw, -0.45f, 1.55f), s2 = local_pt(x, z, o->yaw, 0.65f, 1.7f);
            seat_add(v.x, maxf(gy, world_island_height(v.x, v.z)), v.z, o->yaw, SK_VENDOR, area_of(x, z));
            seat_add(s.x, world_island_height(s.x, s.z), s.z, o->yaw + PI_F + 0.15f, SK_SHOPPER, area_of(x, z));
            seat_add(s2.x, world_island_height(s2.x, s2.z), s2.z, o->yaw + PI_F - 0.25f, SK_SHOPPER, area_of(x, z));
        } else if (o->kind == WC_BOX && o->y1 - o->y0 > 6.0f && o->hx > 2.0f && o->hx < 2.7f && o->hz > 1.8f && o->hz < 2.15f) {
            // a two-storey villa: someone out on the balcony over the plaza
            float W = (o->hx - 0.1f) * 2, D = (o->hz - 0.1f) * 2;
            float hi = ground_max(x, z, maxf(W, D) * 0.55f), lo = ground_min(x, z, maxf(W, D) * 0.62f);
            float fy = lerpf(lo, hi, 0.55f) + 0.12f;
            for (int s = -1; s <= 1; s += 2) {
                V3 q = local_pt(x, z, o->yaw, s * 0.42f, D * 0.5f + 0.52f);
                seat_add(q.x, fy + 2.45f + 0.18f, q.z, o->yaw + s * 0.12f, SK_BALCONY, AREA_PLAZA);
            }
        } else if (o->kind == WC_CYLINDER && o->r < 1.2f && o->y1 - o->y0 > 0.3f) {
            if (graph_dist(x, z) < o->r + 2.0f) obs_add(x, z, maxf(o->r, 0.12f));
        } else if (o->kind == WC_BOX && o->hx < 1.0f && o->hz < 1.0f) {
            if (graph_dist(x, z) < 2.5f) obs_add(x, z, sqrtf(o->hx * o->hx + o->hz * o->hz));
        }
    }
    pi_free(c);
    // the plaza's raised flower beds (props layout), and the towel beside every umbrella
    static const float BEDS[] = {-0.5f, -1.33f, -2.45f};
    for (int i = 0; i < 3; i++) {
        float bx = P.x + sinf(BEDS[i]) * 17.4f, bz = P.z + cosf(BEDS[i]) * 17.4f;
        solid_add_box(bx, bz, 1.4f, 0.85f, BEDS[i] + PI_F * 0.5f, world_island_height(bx, bz) - 1, world_island_height(bx, bz) + 0.7f);
    }
    for (int i = 0; i < s_nseat; i++)
        if (L->seat[i].kind == SK_TOWEL) solid_add_box(L->seat[i].x, L->seat[i].z, 0.6f, 0.6f, 0, L->seat[i].y - 1, L->seat[i].y + 0.3f);
    // the hotel's sea-facing balconies (same layout as the hotel builder)
    for (int f = 1; f < 4; f++)
        for (int b = 0; b < 5; b += 2) {
            float lx = -6.0f + 1.2f + b * 2.4f;
            seat_add(-46.0f + 3.62f, 3.1f + f * 2.6f + 0.16f, 30.0f - lx, PI_F * 0.5f, SK_BALCONY, AREA_MARINA);
        }
    // pier rail: places to fish from
    V3 e = g_spot[SPOT_PIER_END];
    static const float R[][3] = {{-4.0f, -5.4f, PI_F}, {3.6f, -5.4f, PI_F}, {-2.8f, 5.4f, 0}, {6.4f, 3.4f, PI_F * 0.5f}, {-14.0f, -0.95f, PI_F}};
    for (int i = 0; i < ARRAY_LEN(R); i++) seat_add(e.x + R[i][0], PIER_Y, e.z + R[i][1], R[i][2], SK_RAIL, AREA_PIER);
}

// sand for a towel: on the beach, off every walk, clear of props and the beach clearing
static void find_towel_spots(void) {
    V3 B = g_spot[SPOT_BEACH];
    int n = 0;
    for (int k = 0; k < 900 && n < 7; k++) {
        float a = rng_range(&s_rng, -PI_F, PI_F), d = rng_range(&s_rng, g_spot_r[SPOT_BEACH] + 1.6f, 20.0f);
        float x = B.x + sinf(a) * d, z = B.z + cosf(a) * d, h = world_island_height(x, z);
        if (h < 0.5f || h > 1.35f || wt_in_clearing(x, z, 1.0f) || graph_dist(x, z) < 1.9f) continue;
        if (fabsf(world_island_height(x + 0.8f, z) - h) > 0.25f || fabsf(world_island_height(x, z + 0.8f) - h) > 0.25f) continue;
        if (solid_hit(x, z, 1.1f, -5, 50)) continue;
        bool ok = true;
        for (int i = 0; i < s_nseat && ok; i++)
            if (v3_dist_xz(v3(x, 0, z), v3(L->seat[i].x, 0, L->seat[i].z)) < 2.4f) ok = false;
        if (!ok) continue;
        seat_add(x, h + 0.03f, z, sea_yaw(x, z, 10) + rng_range(&s_rng, -0.3f, 0.3f), SK_MYTOWEL, AREA_BEACH);
        n++;
    }
}

// shallow water off the beach, the lagoon side first, clear of the bay clearing
static void find_swim_spots(void) {
    V3 B = g_spot[SPOT_BEACH], bay = g_spot[SPOT_BAY];
    int n = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int k = 0; k < 1200 && n < 7; k++) {
            float a = pass ? rng_range(&s_rng, -PI_F, PI_F) : rng_range(&s_rng, 1.0f, 2.9f);
            float d = pass ? rng_range(&s_rng, 14, 34) : rng_range(&s_rng, 13, 26);
            float x = B.x + sinf(a) * d, z = B.z + cosf(a) * d, h = world_island_height(x, z);
            if (h > -0.95f || h < -2.4f) continue;
            if (v3_dist_xz(v3(x, 0, z), bay) < g_spot_r[SPOT_BAY] + 2 || x > g_pier_start.x - 6) continue;
            // within a short swim of the sand
            bool shore = false;
            for (int i = 0; i < 8 && !shore; i++) shore = world_island_height(x + sinf(TAU_F * i / 8) * 8, z + cosf(TAU_F * i / 8) * 8) > 0.3f;
            if (!shore) continue;
            bool ok = true;
            for (int i = 0; i < s_nseat && ok; i++)
                if (L->seat[i].kind == SK_SWIM && v3_dist_xz(v3(x, 0, z), v3(L->seat[i].x, 0, L->seat[i].z)) < 4.0f) ok = false;
            if (!ok) continue;
            seat_add(x, 0, z, sea_yaw(x, z, 8) + PI_F, SK_SWIM, AREA_SEA);
            n++;
        }
}

// ================================================================ spatial grid

static int cell_of(float x, float z) {
    int i = clampi((int)((x - GRID_X0) / GRID_CELL), 0, GRID_N - 1), j = clampi((int)((z - GRID_X0) / GRID_CELL), 0, GRID_N - 1);
    return j * GRID_N + i;
}

static void grid_build_obs(void) {
    for (int i = 0; i < GRID_N * GRID_N; i++) L->ocell_head[i] = -1;
    for (int i = 0; i < s_nobs; i++) {
        int c = cell_of(L->obs[i].x, L->obs[i].z);
        L->ocell_next[i] = L->ocell_head[c];
        L->ocell_head[c] = (s16)i;
    }
}

static bool agent_active(const Agent* a);

static void grid_build_agents(void) {
    memset(L->cell_head, 0xff, sizeof L->cell_head);
    for (int i = 0; i < s_nag; i++) {
        Agent* a = &L->ag[i];
        if (!agent_active(a) || a->kind == AK_SWIM || a->kind == AK_CREW) continue;
        int c = cell_of(a->x, a->z);
        L->cell_next[i] = L->cell_head[c];
        L->cell_head[c] = (s16)i;
    }
}

// ================================================================ people

// average colour of a character part (they are packed to 565 once built)
static GXColor part_mean(const Mesh* m, GXColor none) {
    if (!m || !m->nverts) return none;
    u32 r = 0, g = 0, b = 0, n = m->nverts;
    bool packed = m->compact;
    for (u32 i = 0; i < n; i++) {
        if (packed) { u16 c = ((const u16*)(const void*)m->clr)[i]; r += (c >> 11) << 3; g += (c >> 5 & 63) << 2; b += (c & 31) << 3; }
        else { r += m->clr[i * 4]; g += m->clr[i * 4 + 1]; b += m->clr[i * 4 + 2]; }
    }
    return rgb((u8)(r / n), (u8)(g / n), (u8)(b / n));
}

static void dress(Agent* a, int cast, u32 seed, bool second) {
    a->peb = *peb_guest(cast);
    // a second visit by the same face comes back in other clothes
    if (second && (seed & 1)) {
        a->peb.outfit = (u8)((a->peb.outfit + 1 + (seed >> 3) % 9) % 10);
        if (a->peb.hat && (seed & 4)) a->peb.hat = 0;
    }
    peb_build(&a->peb, &a->b);
    const Peb* p = &a->peb;
    int body = p->body % PEB_BODIES;
    GXColor skin = peb_skin(p);
    a->col[R_SHIRT] = PEB_OUTFIT[p->outfit % PEB_OUTFITS];
    a->col[R_PANTS] = peb_pants_color(p);
    a->col[R_SKIN] = skin;
    a->col[R_HAIR] = p->hair ? color_scale(peb_hair_color(p), 1.1f) : color_scale(skin, 0.94f);
    a->hair = p->hair ? (hair_covers_ears(p->hair % PEB_HAIRS) ? 2 : 1) : 0;
    int ht = p->hat % PEB_HATS;
    if (ht && hat_covers_hair(ht)) {
        const PartMesh* hm = &g_pm.hat[ht][p->hair != 0][PL_FAR];
        a->col[R_HAIR] = part_mean(hm->fixed, a->col[R_SHIRT]);
        a->hair = 1;
    }
    a->col[R_SHOES] = peb_shoe_color(p);
    a->col[R_EYE] = rgb(40, 34, 32);
    a->col[R_ARM] = body >= 2 ? a->col[R_SHIRT] : skin;
    a->col[R_SHIN] = body == 0 ? skin : a->col[R_PANTS];
}

// the meshes that differ from person to person, the way the character renderer picks them
static void peb_cost_var(const Peb* p, int pl, u32* t, int* d) {
    u32 tt = 0;
    int dd = 0;
    #define M(m) do { const Mesh* mm_ = (m); if (mm_ && mm_->ntris) { tt += mm_->ntris; dd++; } } while (0)
    #define PM(pm) do { M((pm)->tint); M((pm)->fixed); M((pm)->dangle); } while (0)
    int body = p->body % PEB_BODIES, o = p->outfit % PEB_OUTFITS, mode = o == OUTFIT_GOLD ? 1 : o == OUTFIT_PRISM ? 2 : 0;
    M(g_pm.shirt[body][mode][pl]);
    if (pl < PL_MED) M(g_pm.trim[body][pl]);
    int fsh = fh_shell(peb_facial_hair(p));
    if (fsh >= 0) M(g_pm.fhair[fsh][peb_face_shape(p)][pl]);
    int hs = p->hair % PEB_HAIRS, ht = p->hat % PEB_HATS, gl = peb_glasses(p);
    M(g_pm.nose[!hair_covers_ears(hs)][peb_nose_style(p)][pl]);
    if (hs) PM(&g_pm.hair[hs][hat_covers_hair(ht)][pl]);
    if ((p->flags & PEB_FLAG_EARRINGS) && !hair_covers_ears(hs) && pl < PL_MED) M(g_pm.earrings[pl]);
    if (gl) M(g_pm.glasses[gl][pl]);
    if (ht) PM(&g_pm.hat[ht][hs != 0][pl]);
    #undef M
    #undef PM
    *t = tt;
    *d = dd;
}

static void peb_cost(const Peb* p, u16* ct, u8* cd) {
    static const int PL[3] = {PL_FULL, PL_MED, PL_FAR};
    for (int l = 0; l < 3; l++) {
        u32 t;
        int d;
        peb_cost_var(p, PL[l], &t, &d);
        ct[l] = (u16)minf(PEB_BASE_T[l] + t, 65535);
        cd[l] = (u8)(PEB_BASE_D[l] + d);
    }
}

static Agent* agent_new(u8 kind, u8 area, u8 tod) {
    if (s_nag >= MAX_AG) return NULL;
    Agent* a = &L->ag[s_nag++];
    memset(a, 0, sizeof *a);
    a->kind = kind; a->area = area; a->tod = tod;
    a->partner = -1; a->seat = -1;
    u32 seed = rng_u32(&s_rng);
    int nc = peb_guest_count();
    int idx = s_cast_next++;
    dress(a, idx % nc, seed, idx >= nc);
    peb_cost(&a->peb, a->cost_t, a->cost_d);
    a->t = rng_range(&s_rng, 0, 20);
    a->phase = rng_f(&s_rng);
    a->shade = 1;
    a->wave_cd = rng_range(&s_rng, 2, 30);
    a->face = FACE_AUTO;
    a->fslot = -1;
    return a;
}

static void place_on_edge(Agent* a, int from, int to, float t) {
    Node *n0 = &L->node[from], *n1 = &L->node[to];
    a->from = (u16)from; a->to = (u16)to;
    a->x = lerpf(n0->x, n1->x, t); a->z = lerpf(n0->z, n1->z, t); a->y = lerpf(n0->y, n1->y, t);
    a->yaw = fatan2(n1->x - n0->x, n1->z - n0->z);
}

#define PAIR_GAP 0.8f                  // shoulder to shoulder, arms free

static void spawn_walkers(u8 area, int n, int pairs, u8 tod, float speed, u8 kind, u8 carry) {
    int n0 = L->area_n0[area], n1 = L->area_n1[area];
    if (n1 <= n0) return;
    for (int i = 0; i < n; i++) {
        Agent* a = agent_new(kind, area, tod);
        if (!a) return;
        int from = n0 + rng_int(&s_rng, n1 - n0);
        Node* nd = &L->node[from];
        if (!nd->nn) { s_nag--; continue; }
        int to = nd->nb[rng_int(&s_rng, nd->nn)];
        place_on_edge(a, from, to, rng_f(&s_rng));
        a->cruise = speed * rng_range(&s_rng, 0.88f, 1.12f);
        a->speed = a->cruise;
        a->lane = rng_range(&s_rng, -0.5f, 0.5f);
        a->carry = carry;
        if (i < pairs && kind == AK_WALK) {
            Agent* f = agent_new(AK_FOLLOW, area, tod);
            if (!f) return;
            f->partner = (s16)(a - L->ag);
            a->partner = (s16)(f - L->ag);
            f->x = a->x - cosf(a->yaw) * PAIR_GAP; f->z = a->z + sinf(a->yaw) * PAIR_GAP; f->y = a->y; f->yaw = a->yaw;
            f->cruise = a->cruise;
            f->from = a->from; f->to = a->to;
            a->cruise *= 0.94f;
        }
    }
}

static u8 seat_kind_agent(u8 kind) {
    switch (kind) {
        case SK_VENDOR: case SK_SHOPPER: case SK_STAND: case SK_BALCONY: return AK_STAND;
        case SK_RAIL: return AK_FISH;
        case SK_MYTOWEL: return AK_LIE;
        case SK_SWIM: return AK_SWIM;
        default: return AK_SIT;
    }
}

// fill up to `max` free seats of a kind for the given times, each with probability frac
static void spawn_seated(u8 kind, int max, float frac, u8 tod, u8 carry) {
    int done = 0;
    for (int i = 0; i < s_nseat && done < max; i++) {
        Seat* s = &L->seat[i];
        if (s->kind != kind || (s->used & tod)) continue;
        if (rng_f(&s_rng) > frac) continue;
        Agent* a = agent_new(seat_kind_agent(kind), s->area, tod);
        if (!a) return;
        s->used |= tod;
        a->seat = (s16)i;
        a->x = s->x; a->y = s->y; a->z = s->z; a->yaw = s->yaw; a->face_yaw = s->yaw;
        a->px = s->x; a->pz = s->z;
        a->carry = carry;
        if (kind == SK_LOUNGER) a->lean = a->lean_want = -0.86f;
        else if (kind == SK_BENCH) a->lean = a->lean_want = -0.1f;
        else if (kind == SK_MYTOWEL) a->lean = a->lean_want = -1.42f;
        else if (kind == SK_RAIL) a->lean = a->lean_want = -0.3f;
        done++;
    }
}

static bool group_spot_ok(float x, float z) {
    float h = world_island_height(x, z);
    if (graph_dist(x, z) < 1.1f || wt_in_clearing(x, z, 0.2f) || h < 0.3f) return false;
    if (fabsf(world_island_height(x + 0.4f, z) - h) > 0.15f || fabsf(world_island_height(x, z + 0.4f) - h) > 0.15f) return false;
    if (solid_hit(x, z, 0.38f, h + 0.02f, h + 1.6f)) return false;
    for (int i = 0; i < s_nseat; i++)
        if (v3_dist_xz(v3(x, 0, z), v3(L->seat[i].x, 0, L->seat[i].z)) < 0.9f) return false;
    return true;
}

// little groups chatting where they will not block a path or stand in anything
static void spawn_group(float x, float z, int n, u8 area, u8 tod) {
    float r = 0.5f + 0.06f * n;
    // search outward from the wanted spot for a circle every member can stand on
    bool found = false;
    float a0 = 0;
    for (int k = 0; k < 160 && !found; k++) {
        float ang = k * 2.4f, d = 0.25f * sqrtf((float)k);
        float cx = x + sinf(ang) * d, cz = z + cosf(ang) * d;
        a0 = rng_range(&s_rng, 0, TAU_F);
        bool ok = true;
        for (int m = 0; m < n && ok; m++) {
            float a = a0 + TAU_F * m / n;
            ok = group_spot_ok(cx + sinf(a) * r, cz + cosf(a) * r);
        }
        if (ok) { x = cx; z = cz; found = true; }
    }
    if (!found) return;
    for (int k = 0; k < n; k++) {
        float a = a0 + TAU_F * k / n;
        float px = x + sinf(a) * r, pz = z + cosf(a) * r;
        int si = seat_add(px, world_island_height(px, pz), pz, fatan2(x - px, z - pz), SK_STAND, area);
        if (si < 0) return;
        Seat* s = &L->seat[si];
        s->used = tod;
        Agent* g = agent_new(AK_STAND, area, tod);
        if (!g) return;
        g->seat = (s16)si;
        g->x = s->x; g->y = s->y; g->z = s->z; g->yaw = g->face_yaw = s->yaw;
    }
}

static void populate(void) {
    V3 P = g_spot[SPOT_PLAZA];
    // strollers: the plaza and the promenade are the heart of it, quiet at morning and night
    spawn_walkers(AREA_PLAZA, 4, 1, TM | TD | TG | TS, 0.82f, AK_WALK, 0);
    spawn_walkers(AREA_PLAZA, 7, 3, TD | TG, 0.8f, AK_WALK, 0);
    spawn_walkers(AREA_PLAZA, 3, 1, TS, 0.76f, AK_WALK, 0);
    spawn_walkers(AREA_PLAZA, 3, 1, TN, 0.7f, AK_WALK, CARRY_LANTERN);
    spawn_walkers(AREA_TOWN, 2, 0, TM | TD | TG | TS, 0.86f, AK_WALK, 0);
    spawn_walkers(AREA_TOWN, 3, 1, TD | TG, 0.84f, AK_WALK, 0);
    spawn_walkers(AREA_TOWN, 1, 0, TN, 0.74f, AK_WALK, CARRY_LANTERN);
    spawn_walkers(AREA_BEACH, 3, 1, TD | TG, 0.78f, AK_WALK, 0);
    spawn_walkers(AREA_BEACH, 1, 0, TM | TS, 0.8f, AK_WALK, 0);
    spawn_walkers(AREA_PROM, 2, 1, TM | TD | TG | TS, 0.8f, AK_WALK, 0);
    spawn_walkers(AREA_PROM, 4, 2, TD | TG | TS, 0.78f, AK_WALK, 0);
    spawn_walkers(AREA_PROM, 2, 1, TG | TS, 0.72f, AK_WALK, 0);
    spawn_walkers(AREA_PROM, 2, 1, TN, 0.68f, AK_WALK, CARRY_LANTERN);
    spawn_walkers(AREA_PIER, 3, 1, TD | TG | TS, 0.7f, AK_WALK, 0);
    spawn_walkers(AREA_PIER, 2, 1, TS, 0.7f, AK_WALK, 0);
    spawn_walkers(AREA_PIER, 1, 0, TN, 0.65f, AK_WALK, CARRY_LANTERN);
    spawn_walkers(AREA_MARINA, 2, 0, TM | TD | TG, 0.75f, AK_WALK, 0);
    spawn_walkers(AREA_MARINA, 1, 0, TG | TS, 0.72f, AK_WALK, 0);
    spawn_walkers(AREA_TRAIL, 2, 1, TD | TG, 0.8f, AK_WALK, 0);
    spawn_walkers(AREA_TRAIL, 1, 0, TM, 2.1f, AK_JOG, 0);
    // joggers at the water's edge in the morning, the odd one later
    spawn_walkers(AREA_SHORE, 3, 0, TM, 2.3f, AK_JOG, 0);
    spawn_walkers(AREA_SHORE, 1, 0, TD | TG, 2.2f, AK_JOG, 0);
    // at rest: benches and cafe through the day, diners in the evening
    spawn_seated(SK_BENCH, 4, 0.35f, TM, 0);
    spawn_seated(SK_BENCH, 12, 0.7f, TD | TG, 0);
    spawn_seated(SK_BENCH, 6, 0.6f, TS, 0);
    spawn_seated(SK_BENCH, 3, 0.3f, TN, 0);
    spawn_seated(SK_CAFE, 3, 0.6f, TM, 0);
    spawn_seated(SK_CAFE, 4, 0.7f, TD, 0);
    spawn_seated(SK_CAFE, 6, 0.95f, TG | TS, 0);
    spawn_seated(SK_CAFE, 4, 0.8f, TN, 0);
    spawn_seated(SK_VENDOR, 1, 1, TM | TD | TG, 0);
    spawn_seated(SK_SHOPPER, 2, 1, TD | TG, 0);
    spawn_seated(SK_LOUNGER, 8, 0.65f, TD, 0);
    spawn_seated(SK_LOUNGER, 4, 0.4f, TG, 0);
    spawn_seated(SK_LOUNGER, 1, 0.3f, TM, 0);
    spawn_seated(SK_TOWEL, 4, 0.8f, TD, 0);
    spawn_seated(SK_TOWEL, 2, 0.5f, TG, 0);
    spawn_seated(SK_MYTOWEL, 5, 1, TD, 0);
    spawn_seated(SK_MYTOWEL, 2, 1, TG, 0);
    spawn_seated(SK_BALCONY, 1, 0.5f, TM, 0);
    spawn_seated(SK_BALCONY, 2, 0.4f, TD, 0);
    spawn_seated(SK_BALCONY, 3, 0.5f, TG | TS, 0);
    spawn_seated(SK_BALCONY, 2, 0.4f, TN, 0);
    spawn_seated(SK_RAIL, 2, 1, TM, CARRY_ROD);
    spawn_seated(SK_RAIL, 2, 1, TD | TG, CARRY_ROD);
    spawn_seated(SK_RAIL, 1, 1, TS, CARRY_ROD);
    spawn_seated(SK_RAIL, 1, 1, TN, CARRY_ROD);
    spawn_seated(SK_SWIM, 1, 1, TM, 0);
    spawn_seated(SK_SWIM, 5, 1, TD, 0);
    spawn_seated(SK_SWIM, 2, 1, TG, 0);
    spawn_group(P.x + sinf(-0.5f) * 15.6f, P.z + cosf(-0.5f) * 15.6f, 3, AREA_PLAZA, TD | TG | TS);
    spawn_group(P.x + sinf(2.05f) * 15.6f, P.z + cosf(2.05f) * 15.6f, 2, AREA_PLAZA, TD | TG | TN);
    spawn_group(33.0f, 38.6f, 2, AREA_PROM, TG | TS);
}

// ================================================================ boats

enum { BOAT_FERRY, BOAT_YACHT0, BOAT_YACHT1, BOAT_FISHER, BOAT_COUNT };
typedef struct {
    V3 p;
    float yaw, heel, speed, t, wait;
    int leg;
    bool vis;
} Boat;
static Boat s_boat[BOAT_COUNT];
static Mesh *s_ferry, *s_yacht, *s_fisher;
static V3 s_fish_spot[4];
static int s_nfish_spot;

static void build_ferry(void) {
    GXColor hull = rgb(36, 58, 92), white = rgb(242, 240, 234), glass = rgb(52, 66, 84), red = rgb(190, 64, 54), boot = rgb(150, 50, 44);
    mb_begin(0);
    wb_box(v3(0, -0.05f, -0.4f), v3(3.1f, 1.5f, 10.6f), 0, hull);
    wb_box(v3(0, 0.72f, -0.4f), v3(3.14f, 0.12f, 10.64f), 0, white);
    wb_box(v3(0, -0.66f, -0.4f), v3(3.12f, 0.24f, 10.62f), 0, boot);
    // bow: a raked wedge in front of the box hull
    V3 a = v3(-1.55f, 0.78f, 4.9f), b = v3(1.55f, 0.78f, 4.9f), tip = v3(0, 0.95f, 7.1f), lo = v3(0, -0.8f, 5.4f);
    V3 al = v3(-1.55f, -0.8f, 4.9f), bl = v3(1.55f, -0.8f, 4.9f);
    wb_flat_tri(a, tip, b, white);
    wb_flat_quad(al, lo, tip, a, hull);
    wb_flat_quad(lo, bl, b, tip, hull);
    // two decks of cabins with window bands, the bridge forward, a funnel aft
    wb_box(v3(0, 1.4f, -1.0f), v3(2.7f, 1.3f, 7.6f), 0, white);
    wb_box(v3(0, 1.45f, -1.0f), v3(2.74f, 0.42f, 7.2f), 0, glass);
    wb_box(v3(0, 2.45f, -1.6f), v3(2.3f, 0.95f, 4.6f), 0, white);
    wb_box(v3(0, 2.5f, -1.6f), v3(2.34f, 0.32f, 4.2f), 0, glass);
    wb_box(v3(0, 2.55f, 1.25f), v3(2.5f, 0.85f, 1.3f), 0, white);
    wb_box(v3(0, 2.62f, 1.9f), v3(2.3f, 0.32f, 0.05f), 0, glass);
    wb_pole(v3(0, 2.9f, -3.2f), v3(0, 4.4f, -3.3f), 0.38f, 0.34f, 8, white, white, false);
    wb_pole(v3(0, 4.0f, -3.28f), v3(0, 4.45f, -3.3f), 0.35f, 0.345f, 8, red, red, true);
    wb_pole(v3(0, 3.0f, 1.0f), v3(0, 5.2f, 1.0f), 0.05f, 0.04f, 5, white, white, true);
    s_ferry = mb_end();
}

static void sail_tri(V3 a, V3 b, V3 c, GXColor col) {
    wb_flat_tri(a, b, c, col);
    wb_flat_tri(a, c, b, color_scale(col, 0.88f));
}

static void build_yacht(void) {
    mb_begin(0);
    wb_build_sailboat();
    // a set mainsail and jib (the hull is the moored boat's, its furled cover stays on the boom)
    GXColor sail = rgb(246, 244, 236);
    sail_tri(v3(0, 1.55f, 0.48f), v3(0, 6.0f, 0.46f), v3(0, 1.45f, -1.95f), sail);
    sail_tri(v3(0, 5.4f, 0.52f), v3(0, 0.75f, 2.25f), v3(0, 1.25f, 0.6f), color_scale(sail, 0.97f));
    s_yacht = mb_end();
}

static void build_fisher(void) {
    GXColor hull = rgb(52, 92, 80), band = rgb(236, 232, 220), deck = rgb(150, 132, 108), white = rgb(238, 236, 230);
    GXColor glass = rgb(60, 74, 88), orange = rgb(232, 120, 52), dark = rgb(60, 62, 66);
    mb_begin(0);
    wb_box(v3(0, 0.0f, -0.2f), v3(1.9f, 0.9f, 4.4f), 0, hull);
    wb_box(v3(0, 0.47f, -0.2f), v3(1.94f, 0.08f, 4.44f), 0, band);
    V3 a = v3(-0.95f, 0.48f, 2.0f), b = v3(0.95f, 0.48f, 2.0f), tip = v3(0, 0.62f, 3.1f), lo = v3(0, -0.45f, 2.4f);
    wb_flat_tri(a, tip, b, deck);
    wb_flat_quad(v3(-0.95f, -0.45f, 2.0f), lo, tip, a, hull);
    wb_flat_quad(lo, v3(0.95f, -0.45f, 2.0f), b, tip, hull);
    wb_box(v3(0, 0.46f, -0.4f), v3(1.7f, 0.04f, 3.6f), 0, deck);
    wb_box(v3(0, 1.0f, 0.9f), v3(1.2f, 1.0f, 1.1f), 0, white);
    wb_box(v3(0, 1.15f, 1.46f), v3(1.0f, 0.35f, 0.04f), 0, glass);
    wb_box(v3(0, 1.55f, 0.9f), v3(1.35f, 0.1f, 1.25f), 0, dark);
    wb_pole(v3(0, 1.6f, 0.7f), v3(0, 3.6f, 0.7f), 0.05f, 0.04f, 5, white, white, true);
    wb_beam(v3(0, 2.6f, 0.7f), v3(0, 1.4f, -1.9f), 0.04f, 0.04f, white);
    for (int i = 0; i < 3; i++) {
        Mtx m;
        mtx_trs(m, v3(-0.6f + i * 0.6f, 0.62f, -2.0f), 0, v3(0.14f, 0.14f, 0.14f));
        mb_sphere(m, 5, 3, orange);
    }
    wb_box(v3(0.55f, 0.72f, -1.2f), v3(0.5f, 0.5f, 0.6f), 0, rgb(70, 96, 120));
    s_fisher = mb_end();
}

static void find_fish_spots(void) {
    // where the fishing boat works: open water off the lighthouse headland, clear of the bay
    V3 bay = g_spot[SPOT_BAY], lh = g_spot[SPOT_LIGHTHOUSE];
    for (int k = 0; k < 800 && s_nfish_spot < 4; k++) {
        float a = rng_range(&s_rng, -PI_F, PI_F), d = rng_range(&s_rng, 16, 36);
        float x = lh.x + sinf(a) * d, z = lh.z + cosf(a) * d;
        if (world_island_height(x, z) > -2.0f || v3_dist_xz(v3(x, 0, z), bay) < g_spot_r[SPOT_BAY] + 10) continue;
        // never across the runabout's circuit
        float ex = (x - 96) / 22, ez = (z - 12) / 28;
        if (ex * ex + ez * ez < 1.4f) continue;
        const V3 arch = {80, 0, -35.5f};
        bool ok = v3_dist_xz(v3(x, 0, z), arch) > 15;
        for (int i = 0; i < s_nfish_spot; i++) if (v3_dist_xz(v3(x, 0, z), s_fish_spot[i]) < 9) ok = false;
        // the run from the last spot stays in deep water
        for (int i = 1; i < 12 && ok && s_nfish_spot; i++) {
            V3 p = v3_lerp(s_fish_spot[s_nfish_spot - 1], v3(x, 0, z), i / 12.0f);
            if (world_island_height(p.x, p.z) > -1.5f || v3_dist_xz(p, arch) < 13) ok = false;
        }
        if (ok) s_fish_spot[s_nfish_spot++] = v3(x, 0, z);
    }
}

// striped towels under the sunbathers, laid along each one, following the sand
static Mesh* s_towels[TIME_COUNT];

// a towel is only down while its sunbather is: one mesh per time of day
static void build_towels_at(int tod) {
    static const GXColor TC[4] = {{214, 92, 80, 255}, {76, 130, 186, 255}, {232, 190, 84, 255}, {84, 160, 136, 255}};
    mb_begin(0);
    int n = 0;
    for (int i = 0; i < s_nseat; i++) {
        Seat* t = &L->seat[i];
        if (t->kind != SK_MYTOWEL) continue;
        GXColor c = TC[n++ & 3], w = rgb(244, 242, 236);
        if (!((t->used >> tod) & 1)) continue;
        float cy = cosf(t->yaw), sy = sinf(t->yaw);
        // from behind the head to past the feet, in five bands
        for (int b = 0; b < 5; b++) {
            float z0 = -1.0f + b * 0.31f, z1 = z0 + 0.31f;
            V3 q[4];
            float lx[4] = {-0.38f, 0.38f, 0.38f, -0.38f}, lz[4] = {z0, z0, z1, z1};
            for (int k = 0; k < 4; k++) {
                float x = t->x + lx[k] * cy + lz[k] * sy, z = t->z - lx[k] * sy + lz[k] * cy;
                q[k] = v3(x, world_island_height(x, z) + 0.018f, z);
            }
            GXColor col = (b & 1) ? w : c;
            u16 v0 = mb_vert(q[0], v3(0, 1, 0), col), v1 = mb_vert(q[1], v3(0, 1, 0), col);
            u16 v2 = mb_vert(q[2], v3(0, 1, 0), col), v3_ = mb_vert(q[3], v3(0, 1, 0), col);
            // wound to face up whichever way the towel points
            V3 nn = v3_cross(v3_sub(q[1], q[0]), v3_sub(q[2], q[0]));
            if (nn.y > 0) mb_quad(v0, v1, v2, v3_);
            else mb_quad(v0, v3_, v2, v1);
        }
    }
    s_towels[tod] = mb_end();
}

static void build_towels(void) {
    for (int t = 0; t < TIME_COUNT; t++) build_towels_at(t);
}

static void boats_init(void) {
    build_ferry();
    build_yacht();
    build_fisher();
    find_fish_spots();
    memset(s_boat, 0, sizeof s_boat);
    s_boat[BOAT_FERRY].t = 30;
    s_boat[BOAT_YACHT0].t = 17;
    s_boat[BOAT_YACHT1].t = 120;
    if (s_nfish_spot) s_boat[BOAT_FISHER].p = s_fish_spot[0];
    s_boat[BOAT_FISHER].wait = 12;
}

// ferry: out and back on a long line far east of the island, a pause out of sight at each end
static void ferry_pose(Boat* b, float t) {
    const V3 A = {150, 0, -190}, B = {205, 0, 175};
    float len = v3_dist_xz(A, B), sp = 3.4f, run = len / sp, cyc = (run + 50) * 2;
    float u = fmodf(t, cyc);
    bool back = u >= cyc * 0.5f;
    if (back) u -= cyc * 0.5f;
    float s = saturate(u / run);
    V3 p0 = back ? B : A, p1 = back ? A : B;
    b->p = v3_lerp(p0, p1, s);
    b->yaw = fatan2(p1.x - p0.x, p1.z - p0.z);
    b->vis = u < run;
}

static void yacht_pose(Boat* b, float t, V3 c, float rx, float rz, float w) {
    float a = t * w;
    b->p = v3(c.x + sinf(a) * rx, 0, c.z + cosf(a) * rz);
    float dx = cosf(a) * rx * w, dz = -sinf(a) * rz * w;
    b->yaw = fatan2(dx, dz);
    // heeled over by a steady breeze
    b->heel = 0.1f + 0.05f * sinf(t * 0.21f);
    b->vis = true;
}

static void boats_update(float dt) {
    Boat* f = &s_boat[BOAT_FERRY];
    f->t = fmodf(f->t + dt, 2 * (v3_dist_xz(v3(150, 0, -190), v3(205, 0, 175)) / 3.4f + 50));
    ferry_pose(f, f->t);
    Boat* y0 = &s_boat[BOAT_YACHT0];
    y0->t = fmodf(y0->t + dt, TAU_F / 0.018f);
    yacht_pose(y0, y0->t, v3(-128, 0, -30), 34, 62, 0.018f);
    Boat* y1 = &s_boat[BOAT_YACHT1];
    y1->t = fmodf(y1->t + dt, TAU_F / 0.016f);
    yacht_pose(y1, y1->t, v3(10, 0, 118), 70, 18, -0.016f);
    // fishing boat: idles at a spot hauling pots, then motors slowly to the next
    Boat* b = &s_boat[BOAT_FISHER];
    b->vis = s_nfish_spot > 0;
    if (!b->vis) return;
    if (b->wait > 0) {
        b->wait -= dt;
        b->speed = appr(b->speed, 0, 1.2f, dt);
        if (b->wait <= 0) b->leg = (b->leg + 1) % s_nfish_spot;
    } else {
        V3 tgt = s_fish_spot[b->leg];
        float dx = tgt.x - b->p.x, dz = tgt.z - b->p.z, d = sqrtf(dx * dx + dz * dz);
        b->yaw = appr_ang(b->yaw, fatan2(dx, dz), 0.6f, dt);
        b->speed = appr(b->speed, d < 6 ? 0.5f : 1.6f, 0.8f, dt);
        if (d < 1.0f) b->wait = rng_range(&s_rng, 18, 34);
    }
    b->p.x += sinf(b->yaw) * b->speed * dt;
    b->p.z += cosf(b->yaw) * b->speed * dt;
}

static void boat_mtx(const Boat* b, int i, Mtx m) {
    float w = ws_wave(b->p.x, b->p.z);
    float rock = i == BOAT_FERRY ? 0.4f : 1.0f;
    float pitch = (sinf(s_clock * 0.9f + i * 1.7f) * 0.025f - (i == BOAT_FISHER ? b->speed * 0.02f : 0)) * rock;
    float roll = sinf(s_clock * 0.7f + i) * 0.035f * rock + b->heel;
    mtx_trs_euler(m, v3(b->p.x, w * 0.6f + (i == BOAT_FERRY ? 0.15f : 0.05f), b->p.z), v3(pitch, b->yaw, roll), v3(1, 1, 1));
}

// ================================================================ templates and dynamic meshes

static Tpl* tpl_new(int maxv, int maxt) {
    Tpl* t = pi_alloc(sizeof(Tpl), 8, "life template");
    t->p = pi_alloc(sizeof(float) * 3 * maxv, 8, "life template");
    t->n = pi_alloc(sizeof(float) * 3 * maxv, 8, "life template");
    t->part = pi_alloc(maxv, 8, "life template");
    t->role = pi_alloc(maxv, 8, "life template");
    t->idx = pi_alloc(sizeof(u16) * 3 * maxt, 8, "life template");
    t->maxv = maxv;
    t->maxt = maxt;
    return t;
}

static int tv(Tpl* t, float x, float y, float z, float nx, float ny, float nz, u8 part, u8 role) {
    if (t->nv >= t->maxv) return t->maxv - 1;
    int i = t->nv++;
    t->p[i][0] = x; t->p[i][1] = y; t->p[i][2] = z;
    float l = sqrtf(nx * nx + ny * ny + nz * nz) + 1e-6f;
    t->n[i][0] = nx / l; t->n[i][1] = ny / l; t->n[i][2] = nz / l;
    t->part[i] = part; t->role[i] = role;
    return i;
}

static void tt(Tpl* t, int a, int b, int c) {
    if (t->nt >= t->maxt) return;
    t->idx[t->nt * 3] = (u16)a; t->idx[t->nt * 3 + 1] = (u16)b; t->idx[t->nt * 3 + 2] = (u16)c;
    t->nt++;
}

// counter-clockwise seen from `out`
static void tt_out(Tpl* t, int a, int b, int c, V3 out) {
    V3 pa = v3(t->p[a][0], t->p[a][1], t->p[a][2]), pb = v3(t->p[b][0], t->p[b][1], t->p[b][2]), pc = v3(t->p[c][0], t->p[c][1], t->p[c][2]);
    if (v3_dot(v3_cross(v3_sub(pb, pa), v3_sub(pc, pa)), out) < 0) tt(t, a, c, b);
    else tt(t, a, b, c);
}

// a quad seen from both sides
static void tt_both(Tpl* t, int a, int b, int c, int d) {
    tt(t, a, b, c); tt(t, a, c, d); tt(t, a, c, b); tt(t, a, d, c);
}

// tube along +y from y0 to y1 (ring radii r0, r1), with optional caps (1 top, 2 bottom)
static void tpl_tube(Tpl* t, u8 part, int n, float r0, float r1, float y0, float y1, u8 role0, u8 role1, int caps, float ph) {
    int b0 = t->nv;
    for (int k = 0; k < n; k++) {
        float a = TAU_F * k / n + ph, s = sinf(a), c = cosf(a);
        tv(t, s * r0, y0, c * r0, s, 0, c, part, role0);
        tv(t, s * r1, y1, c * r1, s, 0, c, part, role1);
    }
    for (int k = 0; k < n; k++) {
        int i0 = b0 + k * 2, i1 = b0 + ((k + 1) % n) * 2;
        float a = TAU_F * (k + 0.5f) / n + ph;
        V3 out = v3(sinf(a), 0, cosf(a));
        tt_out(t, i0, i1, i1 + 1, out);
        tt_out(t, i0, i1 + 1, i0 + 1, out);
    }
    for (int e = 0; e < 2; e++)
        for (int k = 1; k + 1 < n && (caps & (e ? 2 : 1)); k++) {
            int r = b0 + 1 - e;
            tt_out(t, r, r + k * 2, r + k * 2 + 2, v3(0, e ? -1 : 1, 0));
        }
}

// unit sphere, roles from a callback on the vertex direction
static void tpl_sphere(Tpl* t, u8 part, int seg, int rings, u8 (*role)(float x, float y, float z)) {
    int top = tv(t, 0, 1, 0, 0, 1, 0, part, role(0, 1, 0));
    int r0 = t->nv;
    for (int r = 1; r < rings; r++) {
        float th = PI_F * r / rings, y = cosf(th), rr = sinf(th);
        for (int k = 0; k < seg; k++) {
            float a = TAU_F * k / seg + (r & 1) * PI_F / seg, x = sinf(a) * rr, z = cosf(a) * rr;
            tv(t, x, y, z, x, y, z, part, role(x, y, z));
        }
    }
    int bot = tv(t, 0, -1, 0, 0, -1, 0, part, role(0, -1, 0));
    for (int k = 0; k < seg; k++) tt_out(t, top, r0 + k, r0 + (k + 1) % seg, v3(t->p[r0 + k][0], 0.5f, t->p[r0 + k][2]));
    for (int r = 0; r < rings - 2; r++)
        for (int k = 0; k < seg; k++) {
            int a = r0 + r * seg + k, b = r0 + r * seg + (k + 1) % seg, c = r0 + (r + 1) * seg + k, d = r0 + (r + 1) * seg + (k + 1) % seg;
            V3 out = v3(t->p[a][0] + t->p[d][0], t->p[a][1] + t->p[d][1], t->p[a][2] + t->p[d][2]);
            tt_out(t, a, c, d, out);
            tt_out(t, a, d, b, out);
        }
    int lr = r0 + (rings - 2) * seg;
    for (int k = 0; k < seg; k++) tt_out(t, bot, lr + (k + 1) % seg, lr + k, v3(t->p[lr + k][0], -0.5f, t->p[lr + k][2]));
}

static void dyn_touch(Dyn* d, int slot) {
    u16 lo = d->vbase[slot], hi = (u16)(lo + d->tpl[slot]->nv);
    if (!d->dirty) { d->dlo = lo; d->dhi = hi; }
    else { if (lo < d->dlo) d->dlo = lo; if (hi > d->dhi) d->dhi = hi; }
    d->dirty = 1;
}

static void tpl_runs(Tpl* t) {
    t->nrun = 0;
    for (int v = 0; v < t->nv && t->nrun < 24; v++) {
        if (t->nrun && t->runp[t->nrun - 1] == t->part[v] && t->run1[t->nrun - 1] == v) { t->run1[t->nrun - 1]++; continue; }
        t->run0[t->nrun] = (u16)v;
        t->run1[t->nrun] = (u16)(v + 1);
        t->runp[t->nrun] = t->part[v];
        t->nrun++;
    }
}

static Dyn* dyn_new(Tpl* t, int count, GXColor (*rolecol)(int role)) {
    Dyn* d = pi_alloc(sizeof(Dyn), 8, "life dyn");
    tpl_runs(t);
    mb_begin(0);
    for (int s = 0; s < count && s < DYN_SLOTS; s++) {
        d->tpl[s] = t;
        d->owner[s] = -1;
        u16 base = mb_count();
        d->vbase[s] = base;
        for (int v = 0; v < t->nv; v++)
            mb_vert(v3(0, -500, 0), v3(t->n[v][0], t->n[v][1], t->n[v][2]), rolecol ? rolecol(t->role[v]) : WHITE);
        for (int k = 0; k < t->nt; k++) mb_tri(base + t->idx[k * 3], base + t->idx[k * 3 + 1], base + t->idx[k * 3 + 2]);
        d->nslot++;
    }
    d->m = mb_end();
    d->m->radius = 0;
    d->ntris = (int)d->m->ntris;
    return d;
}

// one part's transform held in locals for a whole run of its vertices
static void dyn_write(Dyn* d, int slot, const PartT* parts) {
    const Tpl* t = d->tpl[slot];
    f32* P = d->m->pos + d->vbase[slot] * 3;
    f32* N = d->m->nrm + d->vbase[slot] * 3;
    for (int r = 0; r < t->nrun; r++) {
        const PartT* q = &parts[t->runp[r]];
        float ox = q->o.x, oy = q->o.y, oz = q->o.z;
        float xx = q->x.x, xy = q->x.y, xz = q->x.z, yx = q->y.x, yy = q->y.y, yz = q->y.z, zx = q->z.x, zy = q->z.y, zz = q->z.z;
        float ux = q->nu.x, uy = q->nu.y, uz = q->nu.z, ax = q->na.x, ay = q->na.y, az = q->na.z, wx = q->nw.x, wy = q->nw.y, wz = q->nw.z;
        for (int v = t->run0[r]; v < t->run1[r]; v++) {
            const float* tp = t->p[v];
            const float* tn = t->n[v];
            float x = tp[0], y = tp[1], z = tp[2], nx = tn[0], ny = tn[1], nz = tn[2];
            f32* pp = P + v * 3;
            f32* np = N + v * 3;
            pp[0] = ox + xx * x + yx * y + zx * z;
            pp[1] = oy + xy * x + yy * y + zy * z;
            pp[2] = oz + xz * x + yz * y + zz * z;
            np[0] = ux * nx + ax * ny + wx * nz;
            np[1] = uy * nx + ay * ny + wy * nz;
            np[2] = uz * nx + az * ny + wz * nz;
        }
    }
    d->live[slot] = 1;
    dyn_touch(d, slot);
}

static void dyn_colors(Dyn* d, int slot, s16 owner, const GXColor* col) {
    if (d->owner[slot] == owner) return;
    d->owner[slot] = owner;
    const Tpl* t = d->tpl[slot];
    u8* C = d->m->clr + d->vbase[slot] * 4;
    dyn_touch(d, slot);
    for (int v = 0; v < t->nv; v++) {
        GXColor c = col[t->role[v]];
        C[0] = c.r; C[1] = c.g; C[2] = c.b; C[3] = c.a;
        C += 4;
    }
}

static void dyn_clear(Dyn* d, int slot) {
    if (!d->live[slot]) return;
    const Tpl* t = d->tpl[slot];
    f32* P = d->m->pos + d->vbase[slot] * 3;
    for (int v = 0; v < t->nv; v++) { P[0] = 0; P[1] = -500; P[2] = 0; P += 3; }
    d->live[slot] = 0;
    dyn_touch(d, slot);
}

static bool dyn_any(const Dyn* d) {
    for (int s = 0; s < d->nslot; s++) if (d->live[s]) return true;
    return false;
}

static void dyn_flush(Dyn* d) {
    if (!d->dirty) return;
    Mesh* m = d->m;
    int n = d->dhi - d->dlo;
    DCFlushRange(m->pos + d->dlo * 3, n * 12);
    DCFlushRange(m->nrm + d->dlo * 3, n * 12);
    DCFlushRange(m->clr + d->dlo * 4, n * 4);
    d->dirty = 0;
}

// a part whose template y axis runs from a to b, sized rx by rz across, turned so x follows `right`
static void part_seg(PartT* q, V3 a, V3 b, float rx, float rz, V3 right) {
    V3 ax = v3_sub(b, a);
    float len = v3_len(ax);
    V3 an = len > 1e-5f ? v3_scale(ax, 1.0f / len) : v3(0, 1, 0);
    V3 u = v3_sub(right, v3_scale(an, v3_dot(right, an)));
    float ul = v3_len(u);
    u = ul > 1e-4f ? v3_scale(u, 1.0f / ul) : (fabsf(an.y) < 0.9f ? v3_norm(v3_cross(an, v3(0, 1, 0))) : v3(1, 0, 0));
    V3 w = v3_cross(u, an);
    q->o = a;
    q->y = ax;
    q->x = v3_scale(u, rx);
    q->z = v3_scale(w, rz);
    q->nu = u; q->na = an; q->nw = w;
}

static void part_frame(PartT* q, V3 o, V3 right, V3 up, V3 fwd, float sx, float sy, float sz) {
    q->o = o;
    q->x = v3_scale(right, sx); q->y = v3_scale(up, sy); q->z = v3_scale(fwd, sz);
    q->nu = right; q->na = up; q->nw = fwd;
}

// ================================================================ skeletons

// the same proportions and gait as the real characters, cheap enough for a crowd
// how high a seated person sits above the ground: benches and cafe chairs, nothing for towels
static float seat_height(const Agent* a) {
    if (a->kind != AK_SIT || a->seat < 0) return 0;
    u8 k = L->seat[a->seat].kind;
    if (k != SK_BENCH && k != SK_CAFE) return 0;
    return maxf(0, a->y - world_island_height(a->x, a->z));
}

static void fig_skel(const Agent* a, PebAnim anim, Skel* s, bool far) {
    const Build* b = &a->b;
    float sy = b->shoulder_y - b->hip_y, arm = b->upper_arm + b->forearm, leg = b->thigh + b->shin;
    V3 root = v3(0, 0, 0), foot[2], hand[2], kp = v3(0, 0, 1), ep[2];
    float pitch = 0.03f, t = a->t;
    bool free_feet = false;
    for (int i = 0; i < 2; i++) {
        float sg = i ? 1.0f : -1.0f;
        foot[i] = v3(sg * b->foot_x, 0, 0);
        hand[i] = v3(sg * (b->shoulder_x + 0.015f), sy - arm * 0.95f, 0.035f);
        ep[i] = v3(sg * 0.3f, 0, -1);
    }
    switch (anim) {
        case PEB_WALK: case PEB_RUN: {
            bool run = anim == PEB_RUN;
            float sp = maxf(a->speed, run ? 2.0f : 0.6f);
            float stride = run ? clampf(0.34f + 0.11f * sp, 0.36f, 0.72f) : clampf(0.24f + 0.12f * sp, 0.22f, 0.46f);
            // at a standstill the stride is nothing, so walking off and stopping never snap
            float go = run ? 1 : saturate((a->speed + a->turn * 0.12f) * 2.6f), q = stride * 0.25f * go;
            for (int i = 0; i < 2; i++) {
                float sg = i ? 1.0f : -1.0f;
                float u = a->phase + i * 0.5f;
                u -= floorf(u);
                float z, lift = 0;
                if (u < 0.5f) z = q * (1 - 4 * u);
                else {
                    float v = (u - 0.5f) * 2;
                    z = -q + 2 * q * smoothstep(0, 1, v);
                    lift = (run ? 0.12f : 0.055f * go) * sinf(v * PI_F);
                }
                foot[i] = v3(sg * b->foot_x * 0.9f, lift, z);
                if (run) {
                    hand[i] = v3(sg * (b->shoulder_x + 0.02f), sy - 0.2f, 0.08f - z * 0.9f);
                    ep[i] = v3(sg * 0.4f, -0.3f, -1);
                } else {
                    hand[i] = v3(sg * (b->shoulder_x + 0.012f), sy - arm * 0.93f, 0.03f - z * 0.85f);
                }
            }
            root.y = (run ? 0.03f : 0.01f) * cosf(a->phase * TAU_F * 2) - (run ? 0.02f : 0.006f);
            pitch = run ? 0.16f : 0.05f;
            break;
        }
        case PEB_SIT: {
            float sh = seat_height(a);
            if (sh > 0.05f) {
                // a bench or cafe chair: feet down toward the ground, hands on the thighs
                root = v3(0, -(b->hip_y - 0.06f), -0.06f);
                for (int i = 0; i < 2; i++) {
                    float sg = i ? 1.0f : -1.0f;
                    foot[i] = v3(sg * b->foot_x * 1.1f, -sh, b->thigh * 0.95f);
                    hand[i] = v3(sg * (b->hip_x + 0.03f), 0.035f, b->thigh * 0.62f);
                    ep[i] = v3(sg * 0.8f, -0.4f, -0.3f);
                }
                kp = v3(0, 0.4f, 1);
                pitch = 0.05f;
                break;
            }
            root = v3(0, -(b->hip_y - 0.075f), -0.05f);
            for (int i = 0; i < 2; i++) {
                float sg = i ? 1.0f : -1.0f;
                foot[i] = v3(sg * b->foot_x * 1.25f, 0, leg * 0.8f);
                hand[i] = v3(sg * (b->hip_x + 0.035f), b->thigh * 0.62f, b->thigh * 0.85f);
                ep[i] = v3(sg * 0.8f, -0.4f, -0.3f);
            }
            kp = v3(0, 1, 0.3f);
            pitch = 0.06f;
            break;
        }
        case PEB_SAD:
            pitch = 0.14f;
            for (int i = 0; i < 2; i++) hand[i] = v3((i ? 1 : -1) * (b->shoulder_x - 0.01f), sy - arm * 0.98f, 0.07f);
            break;
        case PEB_PUSH:
            pitch = 0.36f;
            root = v3(0, -0.05f, -0.04f);
            for (int i = 0; i < 2; i++) {
                float sg = i ? 1.0f : -1.0f;
                hand[i] = v3(sg * (b->shoulder_x - 0.04f), sy + 0.02f, 0.24f);
                ep[i] = v3(sg, -1, 0);
            }
            foot[0] = v3(-b->foot_x, 0, 0.03f);
            foot[1] = v3(b->foot_x, 0, -0.2f);
            break;
        case PEB_SWIM: {
            free_feet = true;
            float w = a->phase * TAU_F;
            root.y = -(b->shoulder_y - 0.015f) + 0.014f * sinf(t * 4.2f);
            if (a->speed > 0.3f) {
                pitch = 0.55f;
                root.y -= 0.04f;
                for (int i = 0; i < 2; i++) {
                    float sg = i ? 1.0f : -1.0f, aa = w + (i ? PI_F : 0);
                    hand[i] = v3(sg * (b->shoulder_x + 0.02f), sy + 0.22f * cosf(aa), 0.2f * sinf(aa) + 0.05f);
                    foot[i] = v3(sg * b->foot_x * 0.6f, 0.08f + 0.05f * sinf(w * 2 + i * PI_F), -0.22f);
                }
            } else {
                pitch = 0.08f;
                for (int i = 0; i < 2; i++) {
                    float sg = i ? 1.0f : -1.0f;
                    hand[i] = v3(sg * (b->shoulder_x + 0.12f + 0.04f * sinf(t * 3 + i)), sy - 0.06f, 0.1f);
                    foot[i] = v3(sg * b->foot_x, 0.06f + 0.04f * sinf(t * 2.6f + i * PI_F), 0.02f);
                }
            }
            break;
        }
        default: {
            // idle: weight on one hip, a slow sway
            float sw = sinf(t * 0.45f + (float)(a - L->ag) * 0.7f);
            root.x = 0.008f * sw;
            foot[0].z = 0.02f;
            foot[1].z = -0.02f;
            break;
        }
    }
    if (a->gest_k > 0.01f) {
        float k = a->gest_k * a->gest_k * (3 - 2 * a->gest_k);
        if (a->gest == PEB_WAVE) {
            float w = sinf(t * TAU_F * 1.6f);
            hand[0] = v3_lerp(hand[0], v3(-b->shoulder_x - 0.11f + 0.05f * w, sy + 0.2f, 0.07f), k);
            ep[0] = v3_lerp(ep[0], v3(-1, -0.8f, 0), k);
        } else {
            float ph = fmodf(t * 1.9f, 1.0f), hop = sinf(ph * PI_F) * k;
            root.y += 0.06f * hop - 0.02f * k;
            pitch -= 0.1f * k;
            for (int i = 0; i < 2; i++) {
                float sg = i ? 1.0f : -1.0f;
                hand[i] = v3_lerp(hand[i], v3(sg * (b->shoulder_x + 0.1f), sy + 0.24f + 0.03f * sinf(t * 12 + i), 0.04f), k);
                ep[i] = v3_lerp(ep[i], v3(sg, -0.2f, -0.5f), k);
                foot[i].y += 0.05f * hop;
            }
        }
    }
    pitch += a->lean;
    float cp = cosf(pitch), sp = sinf(pitch);
    V3 up = v3(0, cp, sp), fwd = v3(0, -sp, cp);
    V3 hipc = v3(root.x, root.y + b->hip_y, root.z);
    #define BODY(q) v3_add(hipc, v3((q).x, (q).y * cp - (q).z * sp, (q).y * sp + (q).z * cp))
    V3 J[17];
    for (int i = 0; i < 2; i++) {
        float sg = i ? 1.0f : -1.0f;
        V3 hip = BODY(v3(sg * b->hip_x, -0.004f, 0));
        V3 ank = free_feet ? v3(root.x + foot[i].x, root.y + foot[i].y + b->ankle_h, root.z + foot[i].z)
                           : v3(root.x + foot[i].x, foot[i].y + b->ankle_h, root.z + foot[i].z);
        V3 knee = far ? v3_scale(v3_add(hip, ank), 0.5f) : ik2(hip, &ank, b->thigh, b->shin, v3(sg * 0.08f + kp.x, kp.y, kp.z));
        V3 sh = BODY(v3(sg * b->shoulder_x, sy, 0));
        V3 hd = BODY(hand[i]);
        V3 pole = v3(ep[i].x, ep[i].y * cp - ep[i].z * sp, ep[i].y * sp + ep[i].z * cp);
        V3 el = far ? v3_scale(v3_add(sh, hd), 0.5f) : ik2(sh, &hd, b->upper_arm, b->forearm, pole);
        V3* q = &J[i * 7];
        q[0] = hip; q[1] = knee; q[2] = ank; q[3] = v3(ank.x, ank.y - b->ankle_h + 0.045f, ank.z + 0.11f);
        q[4] = sh; q[5] = el; q[6] = hd;
    }
    J[14] = hipc;
    J[15] = BODY(v3(0, sy, 0));
    J[16] = BODY(v3(0, b->head_y - b->hip_y, b->head_z));
    #undef BODY
    // to the world
    float cy = cosf(a->yaw), sny = sinf(a->yaw);
    V3 base = v3(a->x, a->y, a->z);
    #define W(q) v3(base.x + (q).x * cy + (q).z * sny, base.y + (q).y, base.z - (q).x * sny + (q).z * cy)
    for (int i = 0; i < 2; i++) {
        V3* q = &J[i * 7];
        s->hip[i] = W(q[0]); s->knee[i] = W(q[1]); s->ank[i] = W(q[2]); s->toe[i] = W(q[3]);
        s->sh[i] = W(q[4]); s->el[i] = W(q[5]); s->hand[i] = W(q[6]);
    }
    s->pelvis = W(J[14]);
    s->chest = W(J[15]);
    s->head = W(J[16]);
    #undef W
    s->right = v3(cy, 0, -sny);
    s->up = v3(up.z * sny, up.y, up.z * cy);
    s->fwd = v3(fwd.z * sny, fwd.y, fwd.z * cy);
    s->hs = b->head_s; s->hsx = b->head_sx; s->wx = b->torso_wx; s->wz = b->torso_wz; s->lw = b->limb_w;
}

// the real character's own pose (its rig as drawn this frame), for a true shadow
static void skel_from_rig(const Agent* a, const Rig* r, Skel* s) {
    const Build* b = &a->b;
    float sy = b->shoulder_y - b->hip_y;
    Mtx w, t0, bl, m, mb;
    mtx_trs(w, v3(a->x, a->y, a->z), a->yaw, v3(1, 1, 1));
    float sq = clampf(r->sq, -0.4f, 0.6f), xz = 1.0f / sqrtf(1 + sq);
    mtx_trs(t0, r->root, r->spin, v3(xz, 1 + sq, xz));
    mtx_mul(m, w, t0);
    mtx_trs_euler(bl, v3(0, b->hip_y, 0), v3(r->pitch, r->yaw, r->roll), v3(1, 1, 1));
    mtx_mul(mb, m, bl);
    for (int i = 0; i < 2; i++) {
        float sg = i ? 1.0f : -1.0f;
        V3 hip = mtx_apply(mb, v3(sg * b->hip_x, -0.004f, 0));
        V3 ankl = v3_add(r->foot[i], v3(0, b->ankle_h - (r->feet_free > 0.5f ? 0 : r->root.y), 0));
        V3 ank = mtx_apply(m, ankl);
        V3 pole = mtx_apply_dir(m, v3(sinf(r->yaw) * r->knee_pole.z + sg * 0.08f, r->knee_pole.y, cosf(r->yaw) * r->knee_pole.z));
        s->knee[i] = ik2(hip, &ank, b->thigh, b->shin, pole);
        s->hip[i] = hip;
        s->ank[i] = ank;
        s->toe[i] = mtx_apply(m, v3_add(ankl, v3(0, -b->ankle_h + 0.045f, 0.11f)));
        V3 sh = mtx_apply(mb, v3(sg * b->shoulder_x, sy, 0));
        V3 hd = mtx_apply(mb, r->hand[i]);
        s->el[i] = ik2(sh, &hd, b->upper_arm, b->forearm, mtx_apply_dir(mb, r->elbow_pole[i]));
        s->sh[i] = sh;
        s->hand[i] = hd;
    }
    s->pelvis = mtx_apply(mb, v3(0, 0, 0));
    s->chest = mtx_apply(mb, v3(0, sy, 0));
    s->head = mtx_apply(mb, v3(0, b->head_y - b->hip_y, b->head_z));
    s->right = v3_norm(mtx_apply_dir(mb, v3(1, 0, 0)));
    s->up = v3_norm(mtx_apply_dir(mb, v3(0, 1, 0)));
    s->fwd = v3_norm(mtx_apply_dir(mb, v3(0, 0, 1)));
    s->hs = b->head_s; s->hsx = b->head_sx; s->wx = b->torso_wx; s->wz = b->torso_wz; s->lw = b->limb_w;
}

static PebAnim anim_of(const Agent* a, PebFace* face);

// the pose a person is in this frame: the real rig when drawn as a real character
#define SK_MAX 96
static Skel s_sk[SK_MAX];
static int s_nsk;

static void agent_skel(Agent* a, Skel* s) {
    if (a->tier == 0) {
        PebInst* in = inst_get(&a->peb, peb_hash(&a->peb), v3(a->x, a->y, a->z));
        skel_from_rig(a, &in->last, s);
        return;
    }
    PebFace f;
    PebAnim an = anim_of(a, &f);
    // the arms' gesture is layered on, the body keeps standing or walking under it
    if (an == PEB_WAVE || an == PEB_CHEER) an = a->speed > 0.12f ? PEB_WALK : PEB_IDLE;
    fig_skel(a, an, s, a->tier == 2);
}

// once per person per frame: the figure, its shadow and whatever it carries share one pose
static const Skel* skel_get(Agent* a, Skel* tmp) {
    if (a->sk >= 0) return &s_sk[a->sk];
    Skel* s = s_nsk < SK_MAX ? &s_sk[s_nsk] : tmp;
    agent_skel(a, s);
    if (s != tmp) a->sk = (s16)s_nsk++;
    return s;
}

// ================================================================ figure meshes

enum { PA_THIGH0, PA_THIGH1, PA_SHIN0, PA_SHIN1, PA_UARM0, PA_UARM1, PA_FARM0, PA_FARM1, PA_HAND0, PA_HAND1, PA_FOOT0, PA_FOOT1,
       PA_TORSO, PA_NECK, PA_HEAD, PA_HAIR, PA_LOCKS, PA_COUNT };
enum { PB_THIGH0, PB_THIGH1, PB_SHIN0, PB_SHIN1, PB_ARM0, PB_ARM1, PB_TORSO, PB_NECK, PB_HEAD, PB_HAIR, PB_COUNT };
#define FIGA_CHUNKS 8
#define FIGA_PER 4
#define FIGB_CHUNKS 4
#define FIGB_PER 12
static Tpl *s_tA, *s_tB;
static Dyn* s_figA[FIGA_CHUNKS];
static Dyn* s_figB[FIGB_CHUNKS];
// a batch's first few slots as lists of their own, shared by all batches: a lone figure costs one figure
#define CUT_B 2                        // the small ones go two at a time
typedef struct { void* dl; u32 size, ntris; } Cut;
static Cut s_cutA[FIGA_PER], s_cutB[FIGB_PER / CUT_B];

static u8 skin_role(float x, float y, float z) { (void)x; (void)y; (void)z; return R_SKIN; }

// pants to the waist, a hard colour change, then the shirt out to the shoulders and in to the neck
static void tpl_torso(Tpl* t, u8 part, int n, bool near) {
    static const float Y[5] = {-0.08f, 0.3f, 0.3f, 0.78f, 1.0f}, R[5] = {0.9f, 0.9f, 0.93f, 1.06f, 0.8f};
    static const u8 RO[5] = {R_PANTS, R_PANTS, R_SHIRT, R_SHIRT, R_SHIRT};
    int b0 = t->nv, rows = near ? 5 : 4;
    for (int r = 0; r < rows; r++)
        for (int k = 0; k < n; k++) {
            float a = TAU_F * k / n + PI_F / n, s = sinf(a), c = cosf(a), up = r == 4 ? 0.8f : r == 3 ? 0.25f : 0;
            tv(t, s * R[r], near || r < 3 ? Y[r] : 1.0f, c * R[r] * (r >= 3 ? 0.92f : 1.0f), s, up, c, part, RO[r]);
        }
    for (int r = 0; r + 1 < rows; r++) {
        if (r == 1) continue;   // the two waist rows sit on each other
        for (int k = 0; k < n; k++) {
            int lo = b0 + r * n, k1 = (k + 1) % n;
            float a = TAU_F * (k + 1.0f) / n;
            V3 out = v3(sinf(a), 0.1f, cosf(a));
            tt_out(t, lo + k, lo + k1, lo + n + k1, out);
            tt_out(t, lo + k, lo + n + k1, lo + n + k, out);
        }
    }
    int rim = b0 + (rows - 1) * n;
    for (int k = 1; k + 1 < n; k++) tt_out(t, rim, rim + k, rim + k + 1, v3(0, 1, 0));
}

// a skull open at the top and the shell of hair that closes it, corner on corner so neither shows through the other
static void tpl_head(Tpl* t, u8 skull, u8 hair, int n, bool near) {
    static const float YN[3] = {0.62f, 0, -0.62f}, YF[2] = {0.62f, -0.5f};
    const float* Y = near ? YN : YF;
    int b0 = t->nv, rows = near ? 3 : 2;
    float s[8], c[8], back = near ? -0.42f : -0.5f;
    for (int k = 0; k < n; k++) { s[k] = sinf(TAU_F * k / n + PI_F / n); c[k] = cosf(TAU_F * k / n + PI_F / n); }
    for (int r = 0; r < rows; r++)
        for (int k = 0; k < n; k++) {
            float q = sqrtf(1 - Y[r] * Y[r]), g = near && r == 1 && c[k] < -0.2f ? 0.9f : 1.04f;
            tv(t, s[k] * q * g, Y[r], c[k] * q * g, s[k] * q, Y[r], c[k] * q, skull, R_SKIN);
        }
    int chin = tv(t, 0, -1, 0, 0, -1, 0, skull, R_SKIN), top;
    for (int k = 0; k < n; k++) {
        int k1 = (k + 1) % n;
        V3 out = v3(s[k] + s[k1], 0, c[k] + c[k1]);
        for (int r = 0; r + 1 < rows; r++) {
            if (!r && c[k] < -0.2f && c[k1] < -0.2f) continue;     // under the hair
            int a = b0 + r * n + k, b = b0 + r * n + k1;
            tt_out(t, a, a + n, b + n, out);
            tt_out(t, a, b + n, b, out);
        }
        tt_out(t, chin, b0 + (rows - 1) * n + k, b0 + (rows - 1) * n + k1, v3(out.x, -1, out.z));
    }
    top = tv(t, 0, 1.1f, -0.03f, 0, 1, 0, hair, R_HAIR);
    b0 = t->nv;
    for (int r = 0; r < 2; r++)
        for (int k = 0; k < n; k++) {
            float y = r ? lerpf(back, 0.5f, smoothstep(-0.2f, 0.75f, c[k])) : 0.66f, q = sqrtf(1 - y * y) * 1.11f;
            tv(t, s[k] * q, y * 1.06f, c[k] * q - 0.02f, s[k] * q, y + 0.2f, c[k] * q, hair, R_HAIR);
        }
    for (int k = 0; k < n; k++) {
        int a = b0 + k, b = b0 + (k + 1) % n;
        V3 out = v3(t->p[a][0] + t->p[b][0], 0.4f, t->p[a][2] + t->p[b][2]);
        tt_out(t, top, a, b, v3(0, 1, 0));
        tt_out(t, a, b, b + n, out);
        tt_out(t, a, b + n, a + n, out);
    }
}

static void build_figure_templates(void) {
    // near: knees, elbows, hands and shoes, a neck, and hair as its own shape
    s_tA = tpl_new(190, 226);
    Tpl* t = s_tA;
    for (int i = 0; i < 2; i++) {
        tpl_tube(t, (u8)(PA_THIGH0 + i), 4, 1.05f, 0.88f, 0, 1.02f, R_PANTS, R_PANTS, 0, 0);
        tpl_tube(t, (u8)(PA_SHIN0 + i), 4, 1.05f, 0.82f, -0.02f, 1, R_SHIN, R_SHIN, 0, 0);
        tpl_tube(t, (u8)(PA_UARM0 + i), 4, 1.1f, 1.05f, -0.12f, 1.02f, R_SHIRT, R_SHIRT, 2, 0);
        tpl_tube(t, (u8)(PA_FARM0 + i), 4, 0.96f, 0.8f, -0.02f, 1, R_ARM, R_ARM, 0, 0);
        tpl_sphere(t, (u8)(PA_HAND0 + i), 4, 2, skin_role);
        tpl_tube(t, (u8)(PA_FOOT0 + i), 4, 1.0f, 1.2f, 0, 1, R_SHOES, R_SHOES, 3, PI_F * 0.25f);
    }
    tpl_torso(t, PA_TORSO, 6, true);
    tpl_tube(t, PA_NECK, 3, 1.1f, 1.0f, 0, 1, R_SKIN, R_SKIN, 0, 0);
    tpl_head(t, PA_HEAD, PA_HAIR, 8, true);
    for (int s = -1; s <= 1; s += 2) {
        float ex = s * 0.32f, ez = 0.975f, w = 0.075f, h = 0.12f;
        int a = tv(t, ex - w, 0, ez, 0, 0, 1, PA_HEAD, R_EYE), b = tv(t, ex, -h, ez - 0.04f, 0, 0, 1, PA_HEAD, R_EYE);
        int c = tv(t, ex + w, 0, ez, 0, 0, 1, PA_HEAD, R_EYE), d = tv(t, ex, h, ez - 0.04f, 0, 0, 1, PA_HEAD, R_EYE);
        tt_out(t, a, b, c, v3(0, 0, 1));
        tt_out(t, a, c, d, v3(0, 0, 1));
    }
    // long hair hangs behind as a curved sheet (y 0..1 down from the nape)
    for (int k = 0; k <= 2; k++) {
        float a = PI_F + (k - 1) * 1.3f;
        for (int r = 0; r < 2; r++) tv(t, sinf(a) * (r ? 0.9f : 1.05f), (float)r, cosf(a) * (r ? 0.95f : 1.12f), sinf(a), 0, cosf(a), PA_LOCKS, R_HAIR);
    }
    for (int k = 0; k < 2; k++) {
        int q = t->nv - 6 + k * 2;
        tt_both(t, q, q + 2, q + 3, q + 1);
    }
    // far: straight limbs, the same hard colour edges
    s_tB = tpl_new(92, 94);
    t = s_tB;
    for (int i = 0; i < 2; i++) {
        tpl_tube(t, (u8)(PB_THIGH0 + i), 3, 1.0f, 0.9f, 0, 1, R_PANTS, R_PANTS, 0, 0);
        tpl_tube(t, (u8)(PB_SHIN0 + i), 3, 0.95f, 0.8f, 0, 1, R_SHIN, R_SHIN, 0, 0);
        tpl_tube(t, (u8)(PB_ARM0 + i), 3, 1.0f, 0.85f, 0, 1, R_ARM, R_ARM, 0, 0);
    }
    tpl_torso(t, PB_TORSO, 4, false);
    tpl_tube(t, PB_NECK, 3, 1.1f, 1.0f, 0, 1, R_SKIN, R_SKIN, 0, 0);
    tpl_head(t, PB_HEAD, PB_HAIR, 6, false);
}

static void part_none(PartT* q, V3 at) { part_frame(q, at, v3(1, 0, 0), v3(0, 1, 0), v3(0, 0, 1), 0, 0, 0); }

// both halves of a limb run on past the joint until their outer edges meet: no gap opens where it bends
static void part_limb(PartT* q0, PartT* q1, V3 a, V3 joint, V3 b, float r0, float r1, V3 right) {
    V3 d0 = v3_norm(v3_sub(joint, a)), d1 = v3_norm(v3_sub(b, joint));
    float c = v3_dot(d0, d1), over = r0 * sqrtf(minf((1 - c) / maxf(1 + c, 0.01f), 1));
    part_seg(q0, a, v3_add(joint, v3_scale(d0, over)), r0, r0, right);
    part_seg(q1, v3_sub(joint, v3_scale(d1, over)), b, r1, r1, right);
}

static void fig_parts_A(const Agent* a, const Skel* s, PartT* q) {
    float lw = s->lw, hx = HX * s->hs * s->hsx, hy = HY * s->hs, hz = HZ * s->hs;
    for (int i = 0; i < 2; i++) {
        part_limb(&q[PA_THIGH0 + i], &q[PA_SHIN0 + i], s->hip[i], s->knee[i], s->ank[i], 0.05f * lw, 0.042f * lw, s->right);
        part_limb(&q[PA_UARM0 + i], &q[PA_FARM0 + i], s->sh[i], s->el[i], s->hand[i], 0.037f * lw, 0.034f * lw, s->right);
        V3 fa = v3_norm(v3_sub(s->hand[i], s->el[i]));
        part_seg(&q[PA_HAND0 + i], v3_add(s->hand[i], v3_scale(fa, 0.012f)), v3_add(s->hand[i], v3_scale(fa, 0.066f)), 0.038f, 0.036f, s->right);
        V3 heel = v3_sub(s->ank[i], v3_scale(v3_sub(s->toe[i], s->ank[i]), 0.35f));
        heel.y = s->toe[i].y;
        part_seg(&q[PA_FOOT0 + i], heel, s->toe[i], 0.047f, 0.038f, s->right);
    }
    part_seg(&q[PA_TORSO], s->pelvis, v3_add(s->chest, v3_scale(s->up, 0.02f)), 0.118f * s->wx, 0.086f * s->wz, s->right);
    part_seg(&q[PA_NECK], s->chest, v3_sub(s->head, v3_scale(s->up, hy * 0.55f)), 0.042f, 0.042f, s->right);
    part_frame(&q[PA_HEAD], s->head, s->right, s->up, s->fwd, hx, hy, hz);
    float hk = a->hair ? 1.0f : 0.95f;
    part_frame(&q[PA_HAIR], s->head, s->right, s->up, s->fwd, hx * hk, hy * hk, hz * hk);
    if (a->hair == 2) part_frame(&q[PA_LOCKS], v3_add(s->head, v3_scale(s->up, hy * 0.1f)), s->right, v3_scale(s->up, -1), s->fwd, hx, hy * 2.1f, hz);
    else part_none(&q[PA_LOCKS], s->head);
}

static void fig_parts_B(const Agent* a, const Skel* s, PartT* q) {
    float lw = s->lw;
    for (int i = 0; i < 2; i++) {
        V3 mid = v3_scale(v3_add(s->hip[i], s->ank[i]), 0.5f);
        part_seg(&q[PB_THIGH0 + i], s->hip[i], mid, 0.05f * lw, 0.05f * lw, s->right);
        part_seg(&q[PB_SHIN0 + i], mid, s->toe[i], 0.045f * lw, 0.045f * lw, s->right);
        part_seg(&q[PB_ARM0 + i], s->sh[i], s->hand[i], 0.036f * lw, 0.036f * lw, s->right);
    }
    part_seg(&q[PB_TORSO], s->pelvis, v3_add(s->chest, v3_scale(s->up, 0.02f)), 0.118f * s->wx, 0.086f * s->wz, s->right);
    part_seg(&q[PB_NECK], s->chest, v3_sub(s->head, v3_scale(s->up, HY * s->hs * 0.55f)), 0.042f, 0.042f, s->right);
    float hk = a->hair ? s->hs : s->hs * 0.95f;
    part_frame(&q[PB_HEAD], s->head, s->right, s->up, s->fwd, HX * s->hs * s->hsx, HY * s->hs, HZ * s->hs);
    part_frame(&q[PB_HAIR], s->head, s->right, s->up, s->fwd, HX * hk * s->hsx, HY * hk, HZ * hk);
}

static void build_cuts(Tpl* t, Cut* cut, int n, int step) {
    for (int c = 0; c < n; c++) {
        Dyn* d = dyn_new(t, (c + 1) * step, NULL);
        Mesh* m = d->m;
        cut[c] = (Cut){m->dl, m->dl_size, m->ntris};
        free(m->pos); free(m->nrm); free(m->clr);
        pi_free(m);
        pi_free(d);
    }
}

static Dyn* figure_batch(Tpl* t, int per, const Cut* all) {
    Dyn* d = dyn_new(t, per, NULL);
    free(d->m->dl);
    d->m->dl = all->dl;
    return d;
}

static void build_figure_meshes(void) {
    build_figure_templates();
    build_cuts(s_tA, s_cutA, FIGA_PER, 1);
    build_cuts(s_tB, s_cutB, FIGB_PER / CUT_B, CUT_B);
    for (int c = 0; c < FIGA_CHUNKS; c++) s_figA[c] = figure_batch(s_tA, FIGA_PER, &s_cutA[FIGA_PER - 1]);
    for (int c = 0; c < FIGB_CHUNKS; c++) s_figB[c] = figure_batch(s_tB, FIGB_PER, &s_cutB[FIGB_PER / CUT_B - 1]);
}

// ================================================================ cast shadows

// limbs as ribbons broadside to the sun, the head a disc, all thrown onto the ground plane
#define SH_MAX 6
#define SH_RIB 12
static Tpl* s_tSh;
static Dyn* s_shadow;

static void build_shadow_mesh(void) {
    s_tSh = tpl_new(SH_RIB * 4 + 9, SH_RIB * 2 + 8);
    Tpl* t = s_tSh;
    for (int r = 0; r < SH_RIB; r++) {
        int b = t->nv;
        for (int k = 0; k < 4; k++) tv(t, 0, 0, 0, 0, 1, 0, 0, 0);
        tt(t, b, b + 1, b + 2);
        tt(t, b, b + 2, b + 3);
    }
    int c = tv(t, 0, 0, 0, 0, 1, 0, 0, 0);
    for (int k = 0; k < 8; k++) tv(t, 0, 0, 0, 0, 1, 0, 0, 0);
    for (int k = 0; k < 8; k++) tt(t, c, c + 1 + k, c + 1 + (k + 1) % 8);
    s_shadow = dyn_new(s_tSh, SH_MAX, NULL);
}

typedef struct { V3 d, n, f; float inv, nf; } ShPlane;

static V3 sh_proj(const ShPlane* pl, V3 p) {
    float t = (pl->nf - (pl->n.x * p.x + pl->n.y * p.y + pl->n.z * p.z)) * pl->inv;
    return v3(p.x + pl->d.x * t, p.y + pl->d.y * t, p.z + pl->d.z * t);
}

static void sh_ribbon(f32** P, ShPlane* pl, V3 a, V3 b, float r) {
    V3 along = v3_sub(b, a), side = v3_cross(along, pl->d);
    // past its joints, so a bent limb has no notch in it
    along = v3_scale(along, r * 0.7f / maxf(v3_len(along), 0.01f));
    a = v3_sub(a, along);
    b = v3_add(b, along);
    float l = v3_len(side);
    side = l > 1e-5f ? v3_scale(side, r / l) : v3(r, 0, 0);
    V3 q[4] = {v3_sub(a, side), v3_add(a, side), v3_add(b, side), v3_sub(b, side)};
    for (int k = 0; k < 4; k++) {
        V3 g = sh_proj(pl, q[k]);
        (*P)[0] = g.x; (*P)[1] = g.y; (*P)[2] = g.z;
        *P += 3;
    }
    pl->nf -= 0.0012f;   // the next piece lies a hair lower: where two overlap only the first one darkens
}

static void shadow_write(int slot, const Skel* s, V3 foot, V3 n, V3 d, float alpha) {
    ShPlane pl = {d, n, v3_add(foot, v3_scale(n, 0.025f)), 0, 0};
    pl.inv = 1.0f / v3_dot(n, d);
    pl.nf = v3_dot(n, pl.f);
    Dyn* dy = s_shadow;
    f32* P = dy->m->pos + dy->vbase[slot] * 3;
    float lw = s->lw;
    for (int i = 0; i < 2; i++) {
        sh_ribbon(&P, &pl, s->hip[i], s->knee[i], 0.05f * lw);
        sh_ribbon(&P, &pl, s->knee[i], s->ank[i], 0.043f * lw);
        sh_ribbon(&P, &pl, s->sh[i], s->el[i], 0.036f * lw);
        sh_ribbon(&P, &pl, s->el[i], s->hand[i], 0.034f * lw);
        V3 heel = v3_sub(s->ank[i], v3_scale(v3_sub(s->toe[i], s->ank[i]), 0.35f));
        sh_ribbon(&P, &pl, heel, s->toe[i], 0.045f);
    }
    sh_ribbon(&P, &pl, s->pelvis, v3_add(s->chest, v3_scale(s->up, 0.03f)), 0.11f * s->wx);
    sh_ribbon(&P, &pl, s->chest, s->head, 0.045f);
    // head: an octagon facing the sun
    V3 u = v3_norm(v3_cross(d, fabsf(d.y) < 0.95f ? v3(0, 1, 0) : v3(1, 0, 0))), w = v3_cross(d, u);
    float hr = HY * s->hs * 0.95f;
    V3 g = sh_proj(&pl, s->head);
    P[0] = g.x; P[1] = g.y; P[2] = g.z;
    P += 3;
    for (int k = 0; k < 8; k++) {
        float a = TAU_F * k / 8;
        V3 q = v3_add(s->head, v3_add(v3_scale(u, cosf(a) * hr * 0.88f), v3_scale(w, sinf(a) * hr)));
        g = sh_proj(&pl, q);
        P[0] = g.x; P[1] = g.y; P[2] = g.z;
        P += 3;
    }
    u8* C = dy->m->clr + dy->vbase[slot] * 4;
    u8 al = (u8)(saturate(alpha) * 255);
    for (int v = 0; v < s_tSh->nv; v++) { C[0] = 18; C[1] = 22; C[2] = 52; C[3] = al; C += 4; }
    dy->live[slot] = 1;
    dyn_touch(dy, slot);
}

// how strong a sun shadow is at this time of day, and the capped ray it falls along
static float sun_shadow(V3* dir) {
    static const float K[TIME_COUNT] = {0.36f, 0.42f, 0.4f, 0.26f, 0.0f};
    V3 d;
    gfx_sun_get(&d, NULL, NULL);
    d = v3_norm(d);
    float flat = sqrtf(d.x * d.x + d.z * d.z);
    if (d.y > -0.85f * flat) d.y = -0.85f * flat;
    if (flat < 1e-4f && d.y > -1e-4f) d = v3(0, -1, 0);
    *dir = v3_norm(d);
    return K[world_time()];
}

static V3 ground_normal(float x, float z) {
    float e = 0.45f;
    float hx = world_island_height(x + e, z) - world_island_height(x - e, z);
    float hz = world_island_height(x, z + e) - world_island_height(x, z - e);
    return v3_norm(v3(-hx, 2 * e, -hz));
}

// ================================================================ critters

#define N_GULL 9
#define N_CRAB 6
#define N_FLY 9
#define N_FISH 2
#define N_ROD 3
#define N_LANT 6
enum { GP_BODY, GP_HEAD, GP_BEAK, GP_TAIL, GP_WI0, GP_WI1, GP_WO0, GP_WO1, GP_LEG, GP_COUNT };
enum { CP_BODY, CP_L0, CP_C0 = CP_L0 + 6, CP_C1, CP_COUNT };
enum { FP_W0, FP_W1, FP_BODY, FP_COUNT };
enum { XP_FISH, XP_SPL, XP_COUNT };
enum { OP_ROD, OP_LINE, OP_COUNT };
// critter colour roles
enum { K_WHITE, K_GREY, K_DARK, K_BEAK, K_LEG, K_CRAB, K_CRAB2, K_WING, K_WING2, K_FISH, K_FOAM, K_ROD, K_LINE, K_LGLASS, K_LFRAME, K_SPLB, K_COUNT };
static Tpl *s_tGull, *s_tCrab, *s_tFly, *s_tFish, *s_tRod, *s_tLant;
static Dyn *s_dGull, *s_dCrab, *s_dFly, *s_dFish, *s_dRod, *s_dLant;

typedef struct { V3 p; float yaw; s8 gull; u8 kind; } Perch;
#define MAX_PERCH 24
static Perch s_perch[MAX_PERCH];
static int s_nperch;

typedef struct {
    V3 p, v;
    float yaw, pitch, bank, flap, flap_k, fold, t, timer, head;
    int perch, target;
    u8 st;
    V3 c, h0, h1, t0, t1;
    float dur, r, w, a0;
} Gull;
enum { GS_PERCH, GS_TAKEOFF, GS_LOOP, GS_LAND, GS_NONE };
static Gull s_gull[N_GULL];

typedef struct { V3 p, home; float yaw, t, timer, dig, gait; u8 st, on; } Crab;
enum { CS_IDLE, CS_WALK, CS_FLEE, CS_HIDDEN };
static Crab s_crab[N_CRAB];

typedef struct { V3 c, p; float t, ph, yaw; GXColor col; } Fly;
static Fly s_fly[N_FLY];

typedef struct { V3 a, b; float t, dur, cd; bool on; } Fish;
static Fish s_fish[N_FISH];

static u8 role_white(float x, float y, float z) { (void)x; (void)y; (void)z; return K_WHITE; }

static void build_gull_tpl(void) {
    Tpl* t = s_tGull = tpl_new(80, 100);
    // body: a long ellipsoid, then head, beak and tail
    tpl_sphere(t, GP_BODY, 6, 4, role_white);
    tpl_sphere(t, GP_HEAD, 5, 3, role_white);
    int bk = tv(t, 0, 0, 1, 0, 0, 1, GP_BEAK, K_BEAK);
    int b1 = tv(t, -0.5f, 0.3f, 0, -1, 0.3f, 0, GP_BEAK, K_BEAK), b2 = tv(t, 0.5f, 0.3f, 0, 1, 0.3f, 0, GP_BEAK, K_BEAK), b3 = tv(t, 0, -0.5f, 0, 0, -1, 0, GP_BEAK, K_BEAK);
    tt_out(t, bk, b1, b2, v3(0, 1, 0.3f));
    tt_out(t, bk, b2, b3, v3(1, -1, 0.3f));
    tt_out(t, bk, b3, b1, v3(-1, -1, 0.3f));
    int ta = tv(t, -0.5f, 0, 0, 0, 1, 0, GP_TAIL, K_GREY), tb = tv(t, 0.5f, 0, 0, 0, 1, 0, GP_TAIL, K_GREY), tc = tv(t, 0, 0, -1, 0, 1, 0, GP_TAIL, K_DARK);
    tt(t, ta, tb, tc);
    tt(t, ta, tc, tb);
    // wings: an inner and an outer panel per side, both faces (part x runs outward, z along the chord)
    for (int i = 0; i < 2; i++)
        for (int o = 0; o < 2; o++) {
            u8 part = (u8)((o ? GP_WO0 : GP_WI0) + i), r1 = o ? K_DARK : K_GREY;
            int a = tv(t, 0, 0, 0.5f, 0, 1, 0, part, K_GREY), b = tv(t, 1, 0, 0.42f, 0, 1, 0, part, r1);
            int c = tv(t, 1, 0, -0.48f, 0, 1, 0, part, r1), d = tv(t, 0, 0, -0.5f, 0, 1, 0, part, K_GREY);
            tt_both(t, a, b, c, d);
        }
    // legs: two thin strips under the body
    for (int i = 0; i < 2; i++) {
        float x = i ? 0.3f : -0.3f;
        int a = tv(t, x - 0.06f, 0, 0, 0, 0, 1, GP_LEG, K_LEG), b = tv(t, x + 0.06f, 0, 0, 0, 0, 1, GP_LEG, K_LEG);
        int c = tv(t, x + 0.05f, -1, 0, 0, 0, 1, GP_LEG, K_LEG), d = tv(t, x - 0.05f, -1, 0, 0, 0, 1, GP_LEG, K_LEG);
        tt_both(t, a, b, c, d);
    }
}

static void build_crab_tpl(void) {
    Tpl* t = s_tCrab = tpl_new(72, 80);
    // body: a flattened dome with a pale belly
    int c0 = tv(t, 0, 1, 0, 0, 1, 0, CP_BODY, K_CRAB);
    int r0 = t->nv;
    for (int k = 0; k < 8; k++) {
        float a = TAU_F * k / 8, x = sinf(a) * (k % 4 == 0 ? 1.0f : 0.92f), z = cosf(a) * 0.78f;
        tv(t, x, 0.25f, z, x, 0.6f, z, CP_BODY, K_CRAB);
    }
    int cb = tv(t, 0, -0.1f, 0, 0, -1, 0, CP_BODY, K_CRAB2);
    for (int k = 0; k < 8; k++) {
        tt_out(t, c0, r0 + k, r0 + (k + 1) % 8, v3(t->p[r0 + k][0], 1, t->p[r0 + k][2]));
        tt_out(t, cb, r0 + (k + 1) % 8, r0 + k, v3(0, -1, 0));
    }
    // legs: each a tapering strip from the body out to the tip (part y)
    for (int l = 0; l < 6; l++) {
        u8 part = (u8)(CP_L0 + l);
        int a = tv(t, -1, 0, 0, 0, 1, 0, part, K_CRAB), b = tv(t, 1, 0, 0, 0, 1, 0, part, K_CRAB);
        int c = tv(t, 0.6f, 1, 0, 0, 1, 0, part, K_CRAB2), d = tv(t, -0.6f, 1, 0, 0, 1, 0, part, K_CRAB2);
        tt_both(t, a, b, c, d);
    }
    // claws: small wedges held in front
    for (int i = 0; i < 2; i++) {
        u8 part = (u8)(CP_C0 + i);
        int a = tv(t, 0, 0.5f, 0, 0, 1, 0, part, K_CRAB), b = tv(t, -0.5f, 0, 0.2f, -1, 0, 0, part, K_CRAB);
        int c = tv(t, 0.5f, 0, 0.2f, 1, 0, 0, part, K_CRAB), d = tv(t, 0, 0, 1, 0, 0, 1, part, K_CRAB2), e = tv(t, 0, -0.4f, 0, 0, -1, 0, part, K_CRAB2);
        tt_out(t, a, b, d, v3(-1, 1, 0.5f)); tt_out(t, a, d, c, v3(1, 1, 0.5f));
        tt_out(t, e, d, b, v3(-1, -1, 0.5f)); tt_out(t, e, c, d, v3(1, -1, 0.5f));
        tt_out(t, a, c, b, v3(0, 0, -1)); tt_out(t, e, b, c, v3(0, 0, -1));
    }
}

static void build_fly_tpl(void) {
    Tpl* t = s_tFly = tpl_new(16, 12);
    for (int i = 0; i < 2; i++) {
        u8 part = (u8)(FP_W0 + i);
        int a = tv(t, 0, 0, 0.1f, 0, 1, 0, part, K_WING), b = tv(t, 1, 0, 0.55f, 0, 1, 0, part, K_WING);
        int c = tv(t, 0.85f, 0, -0.5f, 0, 1, 0, part, K_WING2), d = tv(t, 0, 0, -0.4f, 0, 1, 0, part, K_WING);
        tt_both(t, a, b, c, d);
    }
    int a = tv(t, -0.08f, 0, 0.5f, 0, 1, 0, FP_BODY, K_DARK), b = tv(t, 0.08f, 0, 0.5f, 0, 1, 0, FP_BODY, K_DARK);
    int c = tv(t, 0, 0, -0.6f, 0, 1, 0, FP_BODY, K_DARK);
    tt(t, a, b, c);
    tt(t, a, c, b);
}

static void build_fish_tpl(void) {
    Tpl* t = s_tFish = tpl_new(48, 40);
    // a flat silvery fish, both faces
    int n = tv(t, 0, 0, 1, 0, 1, 0, XP_FISH, K_FISH), u = tv(t, 0, 0.32f, 0.1f, 0, 1, 0, XP_FISH, K_FISH);
    int d = tv(t, 0, -0.26f, 0.1f, 0, 1, 0, XP_FISH, K_WHITE), k = tv(t, 0, 0, -0.6f, 0, 1, 0, XP_FISH, K_FISH);
    int t0 = tv(t, 0, 0.3f, -1.0f, 0, 1, 0, XP_FISH, K_GREY), t1 = tv(t, 0, -0.3f, -1.0f, 0, 1, 0, XP_FISH, K_GREY);
    tt(t, n, u, k); tt(t, n, k, u); tt(t, n, k, d); tt(t, n, d, k);
    tt(t, k, t0, t1); tt(t, k, t1, t0);
    // splash: a crown of uneven jets round the entry point, water-coloured at the root (part x/z the ring, y up)
    for (int s = 0; s < 10; s++) {
        float a = TAU_F * s / 10, a1 = a + 0.2f, h = (s & 1) ? 0.62f : 1.0f;
        int p0 = tv(t, sinf(a), 0, cosf(a), sinf(a), 0.5f, cosf(a), XP_SPL, K_SPLB);
        int p1 = tv(t, sinf(a1), 0, cosf(a1), sinf(a1), 0.5f, cosf(a1), XP_SPL, K_SPLB);
        int p2 = tv(t, sinf(a + 0.1f) * (1 + 0.3f * h), h, cosf(a + 0.1f) * (1 + 0.3f * h), sinf(a), 0.5f, cosf(a), XP_SPL, K_FOAM);
        tt(t, p0, p1, p2);
        tt(t, p0, p2, p1);
    }
}

static void build_rod_tpl(void) {
    Tpl* t = s_tRod = tpl_new(24, 20);
    tpl_tube(t, OP_ROD, 3, 1.0f, 0.35f, 0, 1, K_ROD, K_ROD, 0, 0);
    int a = tv(t, -0.5f, 0, 0, 0, 0, 1, OP_LINE, K_LINE), b = tv(t, 0.5f, 0, 0, 0, 0, 1, OP_LINE, K_LINE);
    int c = tv(t, 0.5f, 1, 0, 0, 0, 1, OP_LINE, K_LINE), d = tv(t, -0.5f, 1, 0, 0, 0, 1, OP_LINE, K_LINE);
    tt_both(t, a, b, c, d);
}

static void build_lantern_tpl(void) {
    Tpl* t = s_tLant = tpl_new(40, 40);
    // glass core, dark cap and base: drawn unlit, so the core reads as the light itself
    tpl_tube(t, 0, 4, 1.0f, 1.0f, 0, 1, K_LGLASS, K_LGLASS, 0, PI_F * 0.25f);
    tpl_tube(t, 0, 4, 1.25f, 0.2f, 1.0f, 1.45f, K_LFRAME, K_LFRAME, 1, PI_F * 0.25f);
    tpl_tube(t, 0, 4, 1.2f, 1.2f, -0.15f, 0.0f, K_LFRAME, K_LFRAME, 2, PI_F * 0.25f);
}

static GXColor crit_col(int role) {
    static const GXColor K[K_COUNT] = {
        [K_WHITE] = {246, 246, 242, 255}, [K_GREY] = {168, 176, 188, 255}, [K_DARK] = {52, 54, 62, 255},
        [K_BEAK] = {232, 180, 64, 255}, [K_LEG] = {214, 150, 120, 255}, [K_CRAB] = {214, 92, 56, 255},
        [K_CRAB2] = {236, 186, 140, 255}, [K_WING] = {246, 222, 92, 255}, [K_WING2] = {236, 150, 60, 255},
        [K_FISH] = {150, 172, 186, 255}, [K_FOAM] = {244, 248, 250, 255}, [K_ROD] = {60, 58, 56, 255},
        [K_LINE] = {226, 226, 220, 255}, [K_LGLASS] = {255, 214, 140, 255}, [K_LFRAME] = {50, 46, 44, 255},
        [K_SPLB] = {150, 196, 208, 255},
    };
    return K[role];
}

static void perch_add(float x, float y, float z, float yaw, u8 kind) {
    if (s_nperch >= MAX_PERCH) return;
    s_perch[s_nperch++] = (Perch){v3(x, y, z), yaw, -1, kind};
}

static void critters_init(void) {
    build_gull_tpl();
    build_crab_tpl();
    build_fly_tpl();
    build_fish_tpl();
    build_rod_tpl();
    build_lantern_tpl();
    s_dGull = dyn_new(s_tGull, N_GULL, crit_col);
    s_dCrab = dyn_new(s_tCrab, N_CRAB, crit_col);
    s_dFly = dyn_new(s_tFly, N_FLY, crit_col);
    s_dFish = dyn_new(s_tFish, N_FISH, crit_col);
    s_dRod = dyn_new(s_tRod, N_ROD, crit_col);
    s_dLant = dyn_new(s_tLant, N_LANT, crit_col);
    // perches: pier rail posts, the end deck's corner posts, the marina spine posts, and wet sand
    float wy = PIER_Y + 0.98f + 0.02f;
    for (int k = 0; k < 5; k += 2)
        for (int s = -1; s <= 1; s += 2) perch_add(g_pier_start.x + 1.0f + k * 2.4f, wy, g_pier_start.z + s * (PIER_W * 0.5f + 0.04f), 0.4f, 0);
    V3 e = g_spot[SPOT_PIER_END];
    float ex0 = e.x - PIER_END_X * 0.5f + 0.12f, ex1 = e.x + PIER_END_X * 0.5f - 0.12f, ez0 = e.z - PIER_END_Z * 0.5f + 0.12f, ez1 = e.z + PIER_END_Z * 0.5f - 0.12f;
    perch_add(ex1, wy, ez0, 0.5f, 0);
    perch_add(ex1, wy, ez1, 0.3f, 0);
    perch_add(ex0 + 3.44f * 2, wy, ez0, 0.6f, 0);
    perch_add(ex1, wy, ez0 + 3.92f, 0.45f, 0);
    for (int k = 0; k < 4; k++)
        for (int s = -1; s <= 1; s += 2) perch_add(-28 + s * 1.1f, 1.32f, 34.0f + k * 4.6f, 0.5f, 0);
    V3 B = g_spot[SPOT_BEACH];
    for (int k = 0; k < 4; k++) {
        float a = rng_range(&s_rng, 1.3f, 2.6f);
        for (float d = 12; d < 30; d += 0.3f) {
            float x = B.x + sinf(a) * d, z = B.z + cosf(a) * d;
            if (world_island_height(x, z) < 0.35f) {
                if (!wt_in_clearing(x, z, 0.5f)) perch_add(x, world_island_height(x, z), z, 0.4f + rng_range(&s_rng, -0.4f, 0.4f), 1);
                break;
            }
        }
    }
    // gulls start on a random spread of perches
    for (int i = 0; i < N_GULL; i++) {
        Gull* g = &s_gull[i];
        memset(g, 0, sizeof *g);
        int p = -1;
        for (int k = 0; k < 40 && p < 0; k++) {
            int c = rng_int(&s_rng, s_nperch);
            if (s_perch[c].gull < 0) p = c;
        }
        if (p < 0) { g->perch = -1; g->st = GS_NONE; continue; }
        s_perch[p].gull = (s8)i;
        g->perch = p;
        g->p = s_perch[p].p;
        g->yaw = s_perch[p].yaw + rng_range(&s_rng, -0.3f, 0.3f);
        g->st = GS_PERCH;
        g->timer = rng_range(&s_rng, 20, 80);
        g->fold = 1;
        g->t = rng_f(&s_rng) * 10;
    }
    // crabs: on the wet sand outside the clearing
    for (int i = 0; i < N_CRAB; i++) {
        Crab* c = &s_crab[i];
        for (int k = 0; k < 200; k++) {
            float a = rng_range(&s_rng, -0.8f, 2.8f), d = rng_range(&s_rng, 12.5f, 26);
            float x = B.x + sinf(a) * d, z = B.z + cosf(a) * d, h = world_island_height(x, z);
            if (h < 0.18f || h > 0.7f || wt_in_clearing(x, z, 0.3f) || graph_dist(x, z) < 1.2f) continue;
            c->home = c->p = v3(x, h, z);
            c->on = 1;
            break;
        }
        c->yaw = rng_range(&s_rng, 0, TAU_F);
        c->timer = rng_range(&s_rng, 1, 6);
        c->st = CS_IDLE;
    }
    // butterflies over the plaza flower beds
    static const float BEDS[] = {-0.5f, -1.33f, -2.45f};
    static const GXColor FC[4] = {{246, 222, 92, 255}, {244, 244, 236, 255}, {236, 150, 60, 255}, {120, 170, 230, 255}};
    V3 P = g_spot[SPOT_PLAZA];
    for (int i = 0; i < N_FLY; i++) {
        Fly* f = &s_fly[i];
        float a = BEDS[i % 3];
        f->c = v3(P.x + sinf(a) * 17.4f, 0, P.z + cosf(a) * 17.4f);
        f->c.y = world_island_height(f->c.x, f->c.z) + 0.55f;
        f->ph = rng_range(&s_rng, 0, 50);
        f->col = FC[i % 4];
        f->p = f->c;
    }
    for (int i = 0; i < N_FISH; i++) s_fish[i].cd = rng_range(&s_rng, 3, 9) + i * 5;
}

static bool spooked(V3 p, float r) {
    if (s_have_eye && v3_dist_xz(p, s_eye) < r && fabsf(s_eye.y - p.y) < 6) return true;
    int ci = (int)((p.x - GRID_X0) / GRID_CELL), cj = (int)((p.z - GRID_X0) / GRID_CELL);
    for (int dj = -1; dj <= 1; dj++)
        for (int di = -1; di <= 1; di++) {
            int i = ci + di, j = cj + dj;
            if (i < 0 || j < 0 || i >= GRID_N || j >= GRID_N) continue;
            for (int k = L->cell_head[j * GRID_N + i]; k >= 0; k = L->cell_next[k]) {
                const Agent* a = &L->ag[k];
                if (a->speed > 0.15f && v3_dist_xz(p, v3(a->x, 0, a->z)) < r && fabsf(a->y - p.y) < 2.5f) return true;
            }
        }
    return false;
}

static V3 hermite(V3 p0, V3 t0, V3 p1, V3 t1, float s, V3* vel) {
    float s2 = s * s, s3 = s2 * s;
    float h00 = 2 * s3 - 3 * s2 + 1, h10 = s3 - 2 * s2 + s, h01 = -2 * s3 + 3 * s2, h11 = s3 - s2;
    float d00 = 6 * s2 - 6 * s, d10 = 3 * s2 - 4 * s + 1, d01 = -6 * s2 + 6 * s, d11 = 3 * s2 - 2 * s;
    *vel = v3_add(v3_add(v3_scale(p0, d00), v3_scale(t0, d10)), v3_add(v3_scale(p1, d01), v3_scale(t1, d11)));
    return v3_add(v3_add(v3_scale(p0, h00), v3_scale(t0, h10)), v3_add(v3_scale(p1, h01), v3_scale(t1, h11)));
}

static void gull_leave(Gull* g, int gi) {
    // out over the water in a lazy circle, then down onto a free perch
    Perch* from = &s_perch[g->perch];
    from->gull = -1;
    float sy = sea_yaw(from->p.x, from->p.z, 10);
    float out = rng_range(&s_rng, 7, 12);
    g->c = v3(from->p.x + sinf(sy) * out, from->p.y + rng_range(&s_rng, 4, 7), from->p.z + cosf(sy) * out);
    g->r = rng_range(&s_rng, 4, 7);
    g->w = (rng_f(&s_rng) < 0.5f ? 1 : -1) * 4.6f / g->r;
    V3 to = v3_sub(from->p, g->c);
    g->a0 = fatan2(to.x, to.z) + (g->w > 0 ? 0.6f : -0.6f);
    V3 entry = v3(g->c.x + sinf(g->a0) * g->r, g->c.y, g->c.z + cosf(g->a0) * g->r);
    V3 tang = v3(cosf(g->a0) * g->w * g->r, 0, -sinf(g->a0) * g->w * g->r);
    g->dur = clampf(v3_dist(g->p, entry) / 4.0f, 1.2f, 3.5f);
    g->h0 = g->p;
    g->t0 = v3_scale(v3(sinf(g->yaw) * 2, 3.5f, cosf(g->yaw) * 2), g->dur);
    g->h1 = entry;
    g->t1 = v3_scale(tang, g->dur);
    g->st = GS_TAKEOFF;
    g->timer = 0;
    // pick where to come down: often the same post, sometimes another free one
    int tgt = -1;
    for (int k = 0; k < 30 && tgt < 0; k++) {
        int c = rng_int(&s_rng, s_nperch);
        if (s_perch[c].gull < 0 && v3_dist(s_perch[c].p, from->p) < 40) tgt = c;
    }
    if (tgt < 0) tgt = (int)(from - s_perch);
    g->target = tgt;
    g->perch = -1;
    s_perch[tgt].gull = (s8)gi;
}

static void gulls_update(float dt) {
    for (int i = 0; i < N_GULL; i++) {
        Gull* g = &s_gull[i];
        if (g->st == GS_NONE) continue;
        g->t = fmodf(g->t + dt, 3600.0f);
        switch (g->st) {
            case GS_PERCH: {
                g->timer -= dt;
                g->head = 0.6f * sinf(g->t * 0.7f + i) * (sinf(g->t * 0.23f + i * 2) > 0.3f ? 1 : 0);
                g->flap = 0;
                g->fold = appr(g->fold, 1, 6, dt);
                // the occasional shuffle round on the post
                if (fmodf(g->t + i * 3.1f, 9.0f) < dt) g->yaw = s_perch[g->perch].yaw + rng_range(&s_rng, -0.5f, 0.5f);
                bool scare = (s_frame + (u32)i) % 6 == 0 && spooked(g->p, s_perch[g->perch].kind ? 3.4f : 2.6f);
                if (g->timer <= 0 || scare) gull_leave(g, i);
                break;
            }
            case GS_TAKEOFF: {
                g->timer += dt;
                float s = saturate(g->timer / g->dur);
                V3 v;
                g->p = hermite(g->h0, g->t0, g->h1, g->t1, s, &v);
                g->v = v3_scale(v, 1.0f / g->dur);
                g->flap = 1;
                if (s >= 1) { g->st = GS_LOOP; g->timer = rng_range(&s_rng, 5, 12); g->a0 = fatan2(g->p.x - g->c.x, g->p.z - g->c.z); }
                break;
            }
            case GS_LOOP: {
                g->timer -= dt;
                g->a0 += g->w * dt;
                g->p = v3(g->c.x + sinf(g->a0) * g->r, g->c.y + 0.4f * sinf(g->t * 0.8f), g->c.z + cosf(g->a0) * g->r);
                g->v = v3(cosf(g->a0) * g->w * g->r, 0.32f * cosf(g->t * 0.8f), -sinf(g->a0) * g->w * g->r);
                g->flap = sinf(g->t * 0.9f + i) > 0.55f ? 1 : 0;
                if (g->timer <= 0) {
                    Perch* to = &s_perch[g->target];
                    V3 in = v3_norm(v3_sub(to->p, g->p));
                    g->dur = clampf(v3_dist(g->p, to->p) / 3.6f, 1.5f, 6);
                    g->h0 = g->p;
                    g->t0 = v3_scale(g->v, g->dur);
                    g->h1 = to->p;
                    g->t1 = v3_scale(v3(in.x * 0.6f, -0.3f, in.z * 0.6f), g->dur);
                    g->st = GS_LAND;
                    g->timer = 0;
                }
                break;
            }
            case GS_LAND: {
                g->timer += dt;
                float s = saturate(g->timer / g->dur);
                V3 v;
                g->p = hermite(g->h0, g->t0, g->h1, g->t1, s, &v);
                g->v = v3_scale(v, 1.0f / g->dur);
                g->flap = s > 0.75f ? 1 : 0;
                if (s >= 1) {
                    g->st = GS_PERCH;
                    g->perch = g->target;
                    g->p = s_perch[g->perch].p;
                    g->yaw = s_perch[g->perch].yaw + rng_range(&s_rng, -0.3f, 0.3f);
                    g->timer = rng_range(&s_rng, 30, 90);
                }
                break;
            }
        }
        g->flap_k = appr(g->flap_k, g->flap, 7, dt);
        if (g->st != GS_PERCH) {
            float hs = sqrtf(g->v.x * g->v.x + g->v.z * g->v.z);
            if (hs > 0.05f) {
                float ny = fatan2(g->v.x, g->v.z);
                float turn = wrap_pi(ny - g->yaw);
                g->yaw = ny;
                g->bank = appr(g->bank, clampf(-turn * 12, -0.6f, 0.6f), 4, dt);
            }
            g->pitch = appr(g->pitch, clampf(-fatan2(g->v.y, maxf(hs, 0.1f)), -0.5f, 0.5f), 4, dt);
            g->fold = appr(g->fold, 0, 6, dt);
        } else {
            g->bank = appr(g->bank, 0, 6, dt);
            g->pitch = appr(g->pitch, 0, 6, dt);
        }
    }
}

static void crabs_update(float dt) {
    for (int i = 0; i < N_CRAB; i++) {
        Crab* c = &s_crab[i];
        if (!c->on) continue;
        c->t += dt;
        c->timer -= dt;
        bool scare = c->st != CS_HIDDEN && c->st != CS_FLEE && (s_frame + (u32)i) % 5 == 0 && spooked(c->p, 2.2f);
        if (scare) {
            c->st = CS_FLEE;
            c->timer = rng_range(&s_rng, 0.7f, 1.2f);
            // sideways toward the water, and then under the sand
            c->yaw = sea_yaw(c->p.x, c->p.z, 6) - PI_F * 0.5f;
        }
        float speed = 0;
        switch (c->st) {
            case CS_IDLE:
                if (c->timer <= 0) {
                    c->st = CS_WALK;
                    c->timer = rng_range(&s_rng, 0.4f, 1.4f);
                    if (rng_f(&s_rng) < 0.5f) c->yaw += PI_F;
                }
                break;
            case CS_WALK:
                speed = 0.32f;
                // sideways walkers: local x (cos yaw, -sin yaw) points home
                if (v3_dist_xz(c->p, c->home) > 1.6f) c->yaw = fatan2(-(c->home.z - c->p.z), c->home.x - c->p.x);
                if (c->timer <= 0) { c->st = CS_IDLE; c->timer = rng_range(&s_rng, 1.5f, 6); }
                break;
            case CS_FLEE:
                speed = 1.1f;
                if (c->timer <= 0) { c->st = CS_HIDDEN; c->timer = rng_range(&s_rng, 10, 20); }
                break;
            case CS_HIDDEN:
                c->dig = appr(c->dig, 1, 5, dt);
                if (c->timer <= 0 && !spooked(c->home, 4)) { c->st = CS_IDLE; c->timer = 2; c->p = c->home; }
                break;
        }
        if (c->st != CS_HIDDEN) c->dig = appr(c->dig, 0, 3, dt);
        // crabs walk sideways: motion is along their local x
        float mx = cosf(c->yaw), mz = -sinf(c->yaw);
        float nx = c->p.x + mx * speed * dt, nz = c->p.z + mz * speed * dt, h = world_island_height(nx, nz);
        if (h > 0.05f && !wt_in_clearing(nx, nz, 0)) { c->p.x = nx; c->p.z = nz; c->p.y = h; }
        else c->yaw += PI_F;
        c->gait = fmodf(c->gait + speed * dt * 14, TAU_F * 64);
    }
}

static void flies_update(float dt) {
    for (int i = 0; i < N_FLY; i++) {
        Fly* f = &s_fly[i];
        f->t = fmodf(f->t + dt, 3600.0f);
        float u = f->t * 0.6f + f->ph;
        V3 np = v3(f->c.x + sinf(u * 1.3f) * 0.9f + sinf(u * 3.1f) * 0.25f, f->c.y + 0.25f * sinf(u * 2.2f) + 0.12f * sinf(u * 5.3f),
                   f->c.z + cosf(u * 0.9f) * 0.7f + cosf(u * 2.7f) * 0.25f);
        V3 d = v3_sub(np, f->p);
        if (d.x * d.x + d.z * d.z > 1e-6f) f->yaw = fatan2(d.x, d.z);
        f->p = np;
    }
}

static void fish_update(float dt) {
    for (int i = 0; i < N_FISH; i++) {
        Fish* f = &s_fish[i];
        if (f->on) {
            f->t += dt;
            if (f->t > f->dur + 0.9f) { f->on = false; f->cd = rng_range(&s_rng, 6, 16); }
            continue;
        }
        f->cd -= dt;
        if (f->cd > 0 || !s_have_eye) continue;
        // jump somewhere in front of the camera, in open water near it
        V3 fw = v3_norm(v3_sub(gfx_current_camera()->target, s_eye));
        for (int k = 0; k < 8 && !f->on; k++) {
            float a = fatan2(fw.x, fw.z) + rng_range(&s_rng, -0.5f, 0.5f), d = rng_range(&s_rng, 9, 38);
            float x = s_eye.x + sinf(a) * d, z = s_eye.z + cosf(a) * d;
            if (world_island_height(x, z) > -1.0f) continue;
            if (s_focus_on && v3_dist_xz(v3(x, 0, z), s_focus) < s_focus_r + 6) continue;
            float yaw = rng_range(&s_rng, 0, TAU_F), len = rng_range(&s_rng, 0.9f, 1.4f);
            f->a = v3(x, 0, z);
            f->b = v3(x + sinf(yaw) * len, 0, z + cosf(yaw) * len);
            f->t = 0;
            f->dur = rng_range(&s_rng, 0.55f, 0.8f);
            f->on = true;
        }
        if (!f->on) f->cd = 1.0f;
    }
}

// ================================================================ update

static bool node_blocked(int i) {
    Node* n = &L->node[i];
    if (s_focus_on && v3_dist_xz(v3(n->x, 0, n->z), s_focus) < s_focus_r + 4.4f) return true;
    // during a match the pier end deck is the game's, whatever it builds there
    if (s_in_game && n->area == AREA_PIER && n->x > 68.5f) return true;
    return false;
}

static int pick_next(Agent* a) {
    Node* n = &L->node[a->to];
    int cand[5], nc = 0;
    for (int k = 0; k < n->nn; k++) {
        int b = n->nb[k];
        if (b == a->from && n->nn > 1) continue;
        if (node_blocked(b)) continue;
        cand[nc++] = b;
    }
    if (!nc) return a->from;
    // keep roughly straight on, and stay near home
    float fx = n->x - L->node[a->from].x, fz = n->z - L->node[a->from].z, fl = sqrtf(fx * fx + fz * fz) + 1e-4f;
    float w[5], sum = 0;
    for (int k = 0; k < nc; k++) {
        Node* b = &L->node[cand[k]];
        float bx = b->x - n->x, bz = b->z - n->z, bl = sqrtf(bx * bx + bz * bz) + 1e-4f;
        float d = (fx * bx + fz * bz) / (fl * bl);
        w[k] = 0.25f + maxf(d, 0) * 1.5f;
        if (b->area != a->area && b->area != n->area) w[k] *= 0.35f;
        if (a->kind == AK_JOG && (b->area == AREA_SHORE || b->area == AREA_PROM || b->area == AREA_TRAIL)) w[k] *= 3;
        if (a->kind == AK_JOG && (b->flags & NF_DECK)) w[k] *= 0.1f;
        sum += w[k];
    }
    float r = rng_f(&s_rng) * sum;
    for (int k = 0; k < nc; k++) { r -= w[k]; if (r <= 0) return cand[k]; }
    return cand[nc - 1];
}

static bool spot_taken(float x, float z, float r, const Agent* me) {
    for (int i = 0; i < s_nag; i++) {
        const Agent* o = &L->ag[i];
        if (o == me || !agent_active(o)) continue;
        if ((o->st == ST_PAUSE || o->kind == AK_STAND || o->kind == AK_SIT || o->kind == AK_FISH) && v3_dist_xz(v3(o->x, 0, o->z), v3(x, 0, z)) < r) return true;
        if (o->st == ST_PAUSE && v3_dist_xz(v3(o->px, 0, o->pz), v3(x, 0, z)) < r) return true;
    }
    return false;
}

static float ground_at(Agent* a) {
    Node *n0 = &L->node[a->from], *n1 = &L->node[a->to];
    if ((n0->flags & NF_DECK) || (n1->flags & NF_DECK)) {
        float ex = n1->x - n0->x, ez = n1->z - n0->z, l2 = ex * ex + ez * ez;
        float t = l2 > 0 ? saturate(((a->x - n0->x) * ex + (a->z - n0->z) * ez) / l2) : 0;
        float y0 = (n0->flags & NF_DECK) ? n0->y : world_island_height(a->x, a->z);
        float y1 = (n1->flags & NF_DECK) ? n1->y : world_island_height(a->x, a->z);
        return lerpf(y0, y1, t);
    }
    return world_island_height(a->x, a->z);
}

// steer around people and posts ahead; returns a speed cap
static float avoid(Agent* a, float fx, float fz, float* dodge_want) {
    float rx = fz, rz = -fx;
    float cap = 9;
    float gx = (a->x - GRID_X0) / GRID_CELL, gz = (a->z - GRID_X0) / GRID_CELL;
    int ci = (int)gx, cj = (int)gz;
    // the cells the 2.6 m look-ahead can reach: this one and its neighbours on the near sides
    int i0 = gx - ci < 0.5f ? ci - 1 : ci, j0 = gz - cj < 0.5f ? cj - 1 : cj;
    int me = (int)(a - L->ag);
    float look = a->kind == AK_JOG ? 3.4f : 2.6f;
    for (int j = j0; j <= j0 + 1; j++)
        for (int i = i0; i <= i0 + 1; i++) {
            if (i < 0 || j < 0 || i >= GRID_N || j >= GRID_N) continue;
            for (int k = L->cell_head[j * GRID_N + i]; k >= 0; k = L->cell_next[k]) {
                if (k == me || k == a->partner) continue;
                Agent* o = &L->ag[k];
                float dx = o->x - a->x, dz = o->z - a->z, d2 = dx * dx + dz * dz;
                if (d2 > look * look || fabsf(o->y - a->y) > 1.2f) continue;
                float d = sqrtf(d2) + 1e-4f;
                // personal space: never overlap; seated and standing people hold their place
                float ps = (o->kind == AK_SIT || o->kind == AK_LIE) ? 0.68f : 0.64f;
                if (d < ps) {
                    bool fixed = o->speed < 0.05f && o->kind != AK_WALK && o->kind != AK_FOLLOW;
                    float push = (ps - d) * (fixed ? 1.0f : 0.5f);
                    a->x -= dx / d * push;
                    a->z -= dz / d * push;
                }
                float along = dx * fx + dz * fz, side = dx * rx + dz * rz;
                if (along <= 0 || along > look || fabsf(side) > 0.85f) continue;
                bool moving = o->speed > 0.2f;
                float ofx = sinf(o->yaw), ofz = cosf(o->yaw), facing = ofx * fx + ofz * fz;
                if (moving && facing > 0.5f) {
                    // same way, slower: fall in behind, or pass on the left when there is room
                    if (o->speed < a->speed - 0.05f) {
                        if (along < (a->kind == AK_JOG ? 1.6f : 1.2f)) cap = minf(cap, o->speed);
                        *dodge_want = side > 0 ? -0.8f : 0.8f;
                    }
                } else if (moving) {
                    // oncoming: both keep right
                    *dodge_want = 0.62f;
                    if (along < 0.9f) cap = minf(cap, 0.3f);
                } else {
                    *dodge_want = side > 0 ? -(0.9f - side) : (0.9f + side);
                    if (along < 0.8f) cap = minf(cap, 0.25f);
                }
            }
            for (int k = L->ocell_head[j * GRID_N + i]; k >= 0; k = L->ocell_next[k]) {
                Obs* o = &L->obs[k];
                float dx = o->x - a->x, dz = o->z - a->z;
                float d = sqrtf(dx * dx + dz * dz), r = o->r + 0.28f;
                if (d < r && d > 1e-4f) {
                    a->x -= dx / d * (r - d);
                    a->z -= dz / d * (r - d);
                }
                float along = dx * fx + dz * fz, side = dx * rx + dz * rz;
                if (along > 0 && along < 2.0f && fabsf(side) < r + 0.2f)
                    *dodge_want = side > 0 ? -(r + 0.25f - side) : (r + 0.25f + side);
            }
        }
    return cap;
}

static void walk_update(Agent* a, float dt) {
    Node *n0 = &L->node[a->from], *n1 = &L->node[a->to];
    float ex = n1->x - n0->x, ez = n1->z - n0->z, el = sqrtf(ex * ex + ez * ez) + 1e-4f;
    float fx = ex / el, fz = ez / el, rx = fz, rz = -fx;
    if (a->st == ST_PAUSE) {
        float qx = a->px - a->x, qz = a->pz - a->z, qd = sqrtf(qx * qx + qz * qz);
        if (qd > 0.12f) {
            a->yaw = appr_ang(a->yaw, fatan2(qx, qz), 5, dt);
            a->speed = appr(a->speed, minf(0.6f, qd * 1.5f), 4, dt);
            a->x += sinf(a->yaw) * a->speed * dt;
            a->z += cosf(a->yaw) * a->speed * dt;
            return;
        }
        a->speed = appr(a->speed, 0, 6, dt);
        a->yaw = appr_ang(a->yaw, a->face_yaw, 2.5f, dt);
        a->timer -= dt;
        if (a->timer <= 0) { a->st = ST_GO; a->timer = 0; }
        return;
    }
    float dodge_want = 0;
    float cap = avoid(a, sinf(a->yaw), cosf(a->yaw), &dodge_want);
    a->dodge = appr(a->dodge, dodge_want, dodge_want != 0 ? 3.0f : 0.8f, dt);
    float hw = minf(n0->hw, n1->hw);
    float off = clampf(a->lane * hw + a->dodge, -hw - 0.3f, hw + 0.3f);
    float tx = n1->x + rx * off, tz = n1->z + rz * off;
    float dx = tx - a->x, dz = tz - a->z, d = sqrtf(dx * dx + dz * dz);
    // aim a little past the corner so walkers round it instead of touching the node
    if (d < 0.9f + a->speed * 0.3f) {
        int nx = pick_next(a);
        if (a->kind != AK_JOG && (n1->flags & NF_VIEW) && rng_f(&s_rng) < 0.45f) {
            // step off the line toward the view, unless someone already stands there
            float side = rng_range(&s_rng, -1.2f, 1.2f);
            float vx = sinf(n1->vyaw), vz = cosf(n1->vyaw);
            bool deck = n1->flags & NF_DECK;
            float step = deck ? 0.6f : 1.1f;
            if (deck) side *= 0.5f;
            float px = n1->x + vx * step + vz * side, pz = n1->z + vz * step - vx * side;
            bool ground_ok = deck ? fabsf(px - n1->x) < 1.4f && fabsf(pz - n1->z) < 1.4f : fabsf(world_island_height(px, pz) - n1->y) < 0.35f;
            if (ground_ok && !spot_taken(px, pz, 1.3f, a) && !solid_hit(px, pz, 0.3f, n1->y, n1->y + 1.5f)) {
                a->st = ST_PAUSE;
                a->timer = rng_range(&s_rng, 5, 12);
                a->face_yaw = n1->vyaw + rng_range(&s_rng, -0.35f, 0.35f);
                a->px = px;
                a->pz = pz;
            }
        } else if (a->kind != AK_JOG && hw >= 0.6f && rng_f(&s_rng) < 0.04f) {
            a->st = ST_PAUSE;
            a->timer = rng_range(&s_rng, 2, 5);
            a->face_yaw = a->yaw + rng_range(&s_rng, -1.4f, 1.4f);
            a->px = a->x;
            a->pz = a->z;
        }
        a->from = a->to;
        a->to = (u16)nx;
        if (rng_f(&s_rng) < 0.3f) a->lane = clampf(a->lane + rng_range(&s_rng, -0.4f, 0.4f), -0.8f, 0.8f);
        return;
    }
    // held up behind slower walkers: rather than queue, step to the edge and let them get ahead
    a->stuck = cap < a->cruise * 0.85f && a->partner < 0 ? a->stuck + dt : maxf(a->stuck - dt * 2, 0);
    if (a->kind != AK_JOG && a->stuck > 2.5f + (float)(hash2((u32)(a - L->ag), 11) % 300) * 0.01f) {
        a->stuck = 0;
        float side = a->lane >= 0 ? 1.0f : -1.0f;
        float px = a->x + rx * side * (hw + 0.45f), pz = a->z + rz * side * (hw + 0.45f);
        bool deck = (n0->flags & NF_DECK) || (n1->flags & NF_DECK);
        if (!deck && fabsf(world_island_height(px, pz) - a->y) < 0.3f && !solid_hit(px, pz, 0.3f, a->y, a->y + 1.5f) && !spot_taken(px, pz, 0.8f, a)) {
            a->st = ST_PAUSE;
            a->timer = rng_range(&s_rng, 3, 7);
            a->face_yaw = fatan2(-rx * side, -rz * side) + rng_range(&s_rng, -0.6f, 0.6f);
            a->px = px;
            a->pz = pz;
        } else {
            u16 t = a->from;
            a->from = a->to;
            a->to = t;
        }
        return;
    }
    // boxed in for a while: give up on this way and head back
    a->timer = a->speed < 0.12f ? a->timer + dt : 0;
    if (a->timer > 2.5f) {
        u16 t = a->from;
        a->from = a->to;
        a->to = t;
        a->timer = 0;
        a->dodge = -a->dodge;
        return;
    }
    float want = fatan2(dx, dz);
    a->yaw = appr_ang(a->yaw, want, a->kind == AK_JOG ? 4.0f : 5.0f, dt);
    float err = fabsf(wrap_pi(want - a->yaw));
    float sp = minf(a->cruise * (err > 1.0f ? 0.3f : 1.0f), cap);
    // a pair walks together: the leader waits for a partner who fell behind
    if (a->partner >= 0) {
        Agent* p = &L->ag[a->partner];
        if (v3_dist_xz(v3(a->x, 0, a->z), v3(p->x, 0, p->z)) > 1.6f) sp = minf(sp, 0.3f);
    }
    a->speed = appr(a->speed, sp, a->kind == AK_JOG ? 2.0f : 3.0f, dt);
    a->x += sinf(a->yaw) * a->speed * dt;
    a->z += cosf(a->yaw) * a->speed * dt;
}

static bool oncoming(const Agent* a) {
    float fx = sinf(a->yaw), fz = cosf(a->yaw);
    int ci = (int)((a->x - GRID_X0) / GRID_CELL), cj = (int)((a->z - GRID_X0) / GRID_CELL);
    for (int dj = -1; dj <= 1; dj++)
        for (int di = -1; di <= 1; di++) {
            int i = ci + di, j = cj + dj;
            if (i < 0 || j < 0 || i >= GRID_N || j >= GRID_N) continue;
            for (int k = L->cell_head[j * GRID_N + i]; k >= 0; k = L->cell_next[k]) {
                const Agent* o = &L->ag[k];
                if (o == a || o->partner == (s16)(a - L->ag) || o->speed < 0.2f) continue;
                float dx = o->x - a->x, dz = o->z - a->z, along = dx * fx + dz * fz, side = dx * fz - dz * fx;
                if (along > 0 && along < 4.5f && fabsf(side) < 1.4f && sinf(o->yaw) * fx + cosf(o->yaw) * fz < -0.3f) return true;
            }
        }
    return false;
}

// the partner is no obstacle to a companion, but never walked through either: round, not across
static void keep_clear(Agent* a, const Agent* o) {
    float dx = a->x - o->x, dz = a->z - o->z, d = sqrtf(dx * dx + dz * dz), gap = PAIR_GAP - 0.1f;
    if (d >= gap) return;
    if (d < 0.01f) { dx = -cosf(o->yaw); dz = sinf(o->yaw); d = 1; }
    a->x = o->x + dx / d * gap;
    a->z = o->z + dz / d * gap;
}

static void follow_update(Agent* a, float dt) {
    Agent* l = &L->ag[a->partner];
    if (l->st == ST_PAUSE) {
        // stand beside the partner and chat, turned half toward them
        float lx = cosf(l->yaw), lz = -sinf(l->yaw);
        float tx = l->x - lx * PAIR_GAP, tz = l->z - lz * PAIR_GAP;
        float dx = tx - a->x, dz = tz - a->z, d = sqrtf(dx * dx + dz * dz);
        if (d > 0.15f) {
            a->yaw = appr_ang(a->yaw, fatan2(dx, dz), 5, dt);
            a->speed = appr(a->speed, minf(0.8f, d * 2), 4, dt);
        } else {
            a->speed = appr(a->speed, 0, 6, dt);
            a->yaw = appr_ang(a->yaw, fatan2(l->x - a->x, l->z - a->z) - 0.6f, 2.5f, dt);
        }
        a->x += sinf(a->yaw) * a->speed * dt;
        a->z += cosf(a->yaw) * a->speed * dt;
        keep_clear(a, l);
        return;
    }
    // walk at the partner's shoulder, or fall in behind while people pass the other way
    float lfx = sinf(l->yaw), lfz = cosf(l->yaw), lrx = lfz, lrz = -lfx;
    if (((s_frame + (u32)(a - L->ag)) & 3) == 0 && oncoming(l)) a->timer = 1.2f;
    else a->timer = maxf(a->timer - dt, 0);
    float side = a->timer > 0 ? 0.0f : PAIR_GAP, back = a->timer > 0 ? -0.85f : 0.1f;
    float tx = l->x - lrx * side + lfx * back, tz = l->z - lrz * side + lfz * back;
    float dx = tx - a->x, dz = tz - a->z, d = sqrtf(dx * dx + dz * dz);
    float along = dx * lfx + dz * lfz;
    float want = d > 0.25f ? fatan2(dx + lfx * 1.2f, dz + lfz * 1.2f) : l->yaw;
    a->yaw = appr_ang(a->yaw, want, 5, dt);
    float sp = clampf(l->speed + along * 1.2f, 0, l->cruise * 1.5f + 0.2f);
    a->speed = appr(a->speed, sp, 4, dt);
    float dummy = 0;
    avoid(a, sinf(a->yaw), cosf(a->yaw), &dummy);
    a->x += sinf(a->yaw) * a->speed * dt;
    a->z += cosf(a->yaw) * a->speed * dt;
    keep_clear(a, l);
    a->from = l->from;
    a->to = l->to;
}

static void react_to_camera(Agent* a, float dt) {
    a->wave_cd -= dt;
    if (a->wave_t > 0) a->wave_t -= dt;
    if (!s_have_eye || a->kind == AK_LOOK) return;
    float dx = s_eye.x - a->x, dz = s_eye.z - a->z, d2 = dx * dx + dz * dz;
    // a pair glance across at each other as they talk
    float lx = a->kind == AK_FOLLOW && sinf(a->t * 0.37f) > 0.6f ? 0.8f : a->idle_look, ly = 0;
    float d = 0, to_cam = 0, off = 9;
    if (d2 < 49) {
        d = sqrtf(d2);
        to_cam = fatan2(dx, dz);
        off = fabsf(wrap_pi(to_cam - a->yaw));
    }
    // a glance at a camera passing close, the odd friendly wave
    if (d2 < 49 && off < 1.3f && (hash2((u32)(a - L->ag), 7) & 3) != 0) {
        lx = clampf(wrap_pi(to_cam - a->yaw) * 0.8f, -1, 1);
        ly = clampf((s_eye.y - a->y - 0.9f) / maxf(d, 1) * 0.8f, -0.6f, 0.6f);
        bool can_wave = a->kind == AK_WALK || a->kind == AK_FOLLOW || a->kind == AK_STAND;
        if (d < 5.0f && a->wave_cd <= 0 && off < 0.9f && can_wave) {
            if ((hash2((u32)(a - L->ag), (u32)(s_clock / 30)) & 7) == 0) a->wave_t = 2.2f;
            a->wave_cd = 40;
        }
    }
    if (a->look_x != lx || a->look_y != ly) {
        a->look_x = appr(a->look_x, lx, 4, dt);
        a->look_y = appr(a->look_y, ly, 4, dt);
        if (fabsf(a->look_x - lx) < 0.01f && fabsf(a->look_y - ly) < 0.01f) { a->look_x = lx; a->look_y = ly; }
    }
}

static void swim_update(Agent* a, float dt) {
    // tread water a while, then a few lazy strokes about the spot
    a->timer -= dt;
    if (a->timer <= 0) {
        if (a->st == ST_PAUSE) {
            a->st = ST_GO;
            a->timer = rng_range(&s_rng, 4, 9);
            float ang = rng_range(&s_rng, 0, TAU_F), r = rng_range(&s_rng, 0.5f, 2.5f);
            a->face_yaw = fatan2(a->px + sinf(ang) * r - a->x, a->pz + cosf(ang) * r - a->z);
        } else {
            a->st = ST_PAUSE;
            a->timer = rng_range(&s_rng, 5, 14);
        }
    }
    float want = a->st == ST_GO ? 0.42f : 0;
    if (v3_dist_xz(v3(a->x, 0, a->z), v3(a->px, 0, a->pz)) > 3.2f) a->face_yaw = fatan2(a->px - a->x, a->pz - a->z);
    a->yaw = appr_ang(a->yaw, a->face_yaw, 1.2f, dt);
    a->speed = appr(a->speed, want, 1.5f, dt);
    float nx = a->x + sinf(a->yaw) * a->speed * dt, nz = a->z + cosf(a->yaw) * a->speed * dt;
    if (world_island_height(nx, nz) < -0.85f) { a->x = nx; a->z = nz; }
    else a->face_yaw += PI_F * 0.5f;
    // treading water sits a little deeper, or the shoulders hang above the surface
    a->y = ws_wave(a->x, a->z) - 0.05f * (1.0f - saturate(a->speed / 0.3f));
    a->phase += dt * (0.6f + 0.25f * a->speed);
}

static void agent_update(Agent* a, float dt) {
    // an hour wraps unseen, and keeps float steps exact however long a session runs
    a->t = a->t + dt > 3600 ? a->t + dt - 3600 : a->t + dt;
    float yaw0 = a->yaw;
    switch (a->kind) {
        case AK_WALK: case AK_JOG: walk_update(a, dt); break;
        case AK_FOLLOW: follow_update(a, dt); break;
        case AK_SWIM: swim_update(a, dt); break;
        case AK_SIT: case AK_STAND: case AK_LIE: case AK_FISH: {
            // seated and standing people shift their weight and look about now and then
            a->timer -= dt;
            if (a->timer <= 0) {
                a->timer = rng_range(&s_rng, 3, 9);
                float base = a->seat >= 0 ? L->seat[a->seat].yaw : a->yaw;
                a->face_yaw = base + (a->kind == AK_STAND ? rng_range(&s_rng, -0.35f, 0.35f) : 0);
                a->idle_look = rng_f(&s_rng) < 0.35f ? 0 : rng_range(&s_rng, -0.75f, 0.75f);
                if (a->kind == AK_FISH) a->lean_want = rng_f(&s_rng) < 0.25f ? -0.45f : -0.3f;
            }
            a->yaw = appr_ang(a->yaw, a->face_yaw, 1.5f, dt);
            a->lean = appr(a->lean, a->lean_want, 2, dt);
            a->speed = 0;
            break;
        }
        case AK_LOOK: {
            // face the game, lean in now and then, react together when the game calls for it
            float to = fatan2(s_focus.x - a->x, s_focus.z - a->z);
            a->timer -= dt;
            if (a->timer <= 0) {
                a->timer = rng_range(&s_rng, 2.5f, 7);
                a->face_yaw = rng_range(&s_rng, -0.3f, 0.3f);
                a->lean_want = rng_f(&s_rng) < 0.3f ? 0.1f : 0.0f;
            }
            if (a->react_delay > 0) a->react_delay -= dt;
            else if (a->react_t > 0) {
                a->react_t -= dt;
                if (a->react == RE_GASP) a->lean_want = a->react_t > 0.9f ? -0.14f : 0.08f;
                if (a->react_t <= 0) { a->react = RE_NONE; a->lean_want = 0; }
            }
            a->yaw = appr_ang(a->yaw, to + a->face_yaw, 2, dt);
            a->lean = appr(a->lean, a->lean_want, 5, dt);
            a->look_x = appr(a->look_x, -a->face_yaw * 1.2f, 3, dt);
            a->speed = 0;
            break;
        }
        case AK_CREW: {
            Boat* b = &s_boat[BOAT_FISHER];
            Mtx m;
            boat_mtx(b, BOAT_FISHER, m);
            V3 p = mtx_apply(m, v3(0.15f, 0.48f, -0.9f));
            a->x = p.x; a->y = p.y; a->z = p.z;
            a->yaw = b->yaw + PI_F * 0.85f;
            a->speed = 0;
            a->lean_want = b->wait > 0 && sinf(a->t * 0.5f) > 0 ? 0.35f : 0.0f;
            a->lean = appr(a->lean, a->lean_want, 2, dt);
            return;
        }
    }
    if (a->kind == AK_WALK || a->kind == AK_FOLLOW || a->kind == AK_JOG) {
        a->y = ground_at(a);
        float sp = a->speed;
        float stride = a->kind == AK_JOG ? clampf(0.34f + 0.11f * sp, 0.36f, 0.72f) : clampf(0.24f + 0.12f * sp, 0.22f, 0.46f);
        a->phase += maxf(sp, minf(a->turn * 0.22f, 0.5f)) * dt / stride;
        if (a->phase > 1000) a->phase -= 1000;
        if (s_focus_on && v3_dist_xz(v3(a->x, 0, a->z), s_focus) < s_focus_r + 4.2f) a->hide = 1;
    }
    a->turn = appr(a->turn, a->kind == AK_SIT || a->kind == AK_LIE ? 0 : fabsf(wrap_pi(a->yaw - yaw0)) / dt, 10, dt);
    PebFace pf;
    PebAnim an = anim_of(a, &pf);
    bool gesture = an == PEB_WAVE || an == PEB_CHEER;
    if (gesture) a->gest = (u8)an;
    a->gest_k = clampf(a->gest_k + (gesture ? dt : -dt) * 5.5f, 0, 1);
    react_to_camera(a, dt);
    if ((s_frame + (u32)(a - L->ag)) % 32 == 0) a->shade = world_shade(a->x, a->z);
}

// out today, not cleared away for a game, and not on a deck a match has taken over
static bool agent_active(const Agent* a) {
    if (!tod_on(a) || a->hide) return false;
    if (a->kind == AK_LOOK) return a->look_on;
    if (a->kind == AK_CREW) return s_boat[BOAT_FISHER].vis;
    if (s_in_game && a->x > 68.5f && a->area == AREA_PIER && a->y > 1.0f) return false;
    return true;
}

void world_life_update(void) {
    if (!s_ready) return;
    // nobody is looking at the island (a menu, a game with its own arena): hold still until they are
    if (++s_undrawn > 3) {
        s_ms_upd = s_ms_draw = 0;
        return;
    }
    u64 t0 = gettime();
    s_frame++;
    s_clock = fmodf(s_clock + DT, 3600.0f);
    s_tod = world_time();
    s_in_game = in_game();
    grid_build_agents();
    for (int i = 0; i < s_nag; i++) {
        Agent* a = &L->ag[i];
        if (!agent_active(a)) continue;
        // far from the camera and out of sight: tick at a quarter rate
        float de = s_have_eye ? v3_dist_xz(v3(a->x, 0, a->z), s_eye) : 0;
        if (de < 28 || a->kind == AK_CREW || a->kind == AK_LOOK) agent_update(a, DT);
        else if (a->seen && de < 70) { if (((s_frame + (u32)i) & 1) == 0) agent_update(a, DT * 2); }
        else if (((s_frame + (u32)i) & 3) == 0) agent_update(a, DT * 4);
    }
    s_ms_agents = lerpf(s_ms_agents, ticks_to_microsecs(gettime() - t0) / 1000.0f, 0.3f);
    boats_update(DT);
    gulls_update(DT);
    crabs_update(DT);
    if (world_time() <= TIME_GOLDEN) flies_update(DT);
    fish_update(DT);
    s_ms_upd = lerpf(s_ms_upd, ticks_to_microsecs(gettime() - t0) / 1000.0f, 0.3f);
    s_ms_draw = lerpf(s_ms_draw, s_ms_frame_draw, 0.3f);
    s_ms_frame_draw = 0;
}

// ================================================================ focus and reactions

// a spot an onlooker can stand: level with the game, off the water, clear of anything solid
static bool stand_ok(float x, float z, float gy) {
    float h = world_island_height(x, z);
    if (fabsf(h - gy) > 0.7f || h < 0.25f) return false;
    for (int k = 0; k < 4; k++) {
        float hx = world_island_height(x + sinf(k * PI_F * 0.5f) * 0.4f, z + cosf(k * PI_F * 0.5f) * 0.4f);
        if (fabsf(hx - h) > 0.18f) return false;
    }
    if (solid_hit(x, z, 0.32f, h + 0.05f, h + 1.6f)) return false;
    // games stand people along the pier's rails, so onlookers leave that way open
    V3 e = g_spot[SPOT_PIER_END];
    float rx = PIER_END_X * 0.5f - fabsf(x - e.x), rz = PIER_END_Z * 0.5f - fabsf(z - e.z);
    if (rx > -0.2f && rz > -0.2f && minf(rx, rz) < 1.5f) return false;
    // the sitters, stall and furniture people keep their places
    for (int i = 0; i < s_nseat; i++) {
        const Seat* s = &L->seat[i];
        if (s->used && v3_dist_xz(v3(s->x, 0, s->z), v3(x, 0, z)) < 0.7f) return false;
    }
    return true;
}

static bool plays_now(const Peb* p) {
    for (int i = 0; i < s_nplayer; i++) if (!strcmp(p->name, s_player[i].name)) return true;
    return false;
}

static void focus_place(void) {
    s_nnear_solid = 0;
    for (int i = 0; i < s_nsolid && s_nnear_solid < 160; i++) {
        const Solid* so = &L->solid[i];
        if (v3_dist_xz(v3(so->x, 0, so->z), s_focus) < s_focus_r + 3.0f + so->hx + so->hz) s_near_solid[s_nnear_solid++] = (s16)i;
    }
    // two staggered rows round the circle, the side toward the camera left open
    float gy = s_focus_ground;
    V3 cam = s_have_eye ? s_eye : v3(s_focus.x, 0, s_focus.z + 10);
    float cam_a = fatan2(cam.x - s_focus.x, cam.z - s_focus.z);
    // nobody watches themselves play
    s16 who[MAX_LOOK];
    int placed = 0, nwho = 0;
    for (int j = 0; j < s_nlook; j++) {
        L->ag[s_look0 + j].look_on = 0;
        if (!plays_now(&L->ag[s_look0 + j].peb)) who[nwho++] = (s16)(s_look0 + j);
    }
    for (int row = 0; row < 2 && placed < nwho && s_focus_crowd; row++) {
        float R = s_focus_r + (row ? 1.65f : 0.9f);
        int n = (int)(TAU_F * R / (row ? 0.95f : 0.82f));
        for (int k = 0; k < n && placed < nwho; k++) {
            // fill from the far side outwards so the crowd faces the camera
            int kk = (k & 1) ? (k + 1) / 2 : -(k / 2);
            float a = cam_a + PI_F + kk * TAU_F / n + (row ? PI_F / n : 0);
            if (fabsf(wrap_pi(a - cam_a)) < 1.05f) continue;
            // loose clumps with the odd gap, not a drilled line
            if (rng_f(&s_rng) < 0.18f) continue;
            a += rng_range(&s_rng, -0.25f, 0.25f) * TAU_F / n;
            float rr = R + rng_range(&s_rng, -0.18f, 0.22f);
            float x = s_focus.x + sinf(a) * rr, z = s_focus.z + cosf(a) * rr;
            if (!stand_ok(x, z, gy)) continue;
            bool clash = false;
            for (int j = 0; j < placed && !clash; j++) {
                Agent* o = &L->ag[who[j]];
                if (v3_dist_xz(v3(o->x, 0, o->z), v3(x, 0, z)) < 0.66f) clash = true;
            }
            if (clash) continue;
            Agent* o = &L->ag[who[placed]];
            o->x = x; o->z = z; o->y = world_island_height(x, z);
            o->yaw = fatan2(s_focus.x - x, s_focus.z - z);
            o->face_yaw = 0;
            o->look_on = 1;
            o->hide = 0;
            o->react = RE_NONE;
            o->react_t = 0;
            o->timer = rng_range(&s_rng, 0, 3);
            placed++;
        }
    }
    s_focus_placed = true;
    s_focus_seen = false;
    s_nnear_solid = -1;
}

static void focus_set(V3 center, float radius, bool crowd) {
    if (!s_ready) return;
    bool on = radius > 0;
    if (on && s_focus_on && crowd == s_focus_crowd && v3_dist_xz(center, s_focus) < 0.3f && fabsf(radius - s_focus_r) < 0.1f) return;
    s_focus_crowd = crowd;
    if (!on && !s_focus_on) return;
    s_focus = center;
    s_focus_r = maxf(radius, 0);
    s_focus_on = on;
    s_focus_ground = world_island_height(center.x, center.z);
    for (int i = 0; i < s_nag; i++) {
        Agent* a = &L->ag[i];
        if (a->kind == AK_LOOK) { a->look_on = 0; continue; }
        bool moving = a->kind == AK_WALK || a->kind == AK_FOLLOW || a->kind == AK_JOG;
        a->hide = on && a->kind != AK_SWIM && a->kind != AK_CREW && v3_dist_xz(v3(a->x, 0, a->z), center) < radius + (moving ? 4.2f : 1.2f);
    }
    // placed on the next draw, once the game's camera is known
    s_focus_placed = false;
}

void world_life_focus(V3 center, float radius) { focus_set(center, radius, true); }
void world_life_clear(V3 center, float radius) { focus_set(center, radius, false); }

void world_life_players(const Peb* p, int n) {
    s_nplayer = clampi(n, 0, (int)ARRAY_LEN(s_player));
    memcpy(s_player, p, sizeof *p * (size_t)s_nplayer);
    // a crowd already standing stays put: placing it again would leave open whatever side the camera is on now
    for (int j = 0; j < s_nlook && s_focus_placed; j++)
        if (plays_now(&L->ag[s_look0 + j].peb)) L->ag[s_look0 + j].look_on = 0;
}

void world_life_react(int kind) {
    if (!s_ready || !s_focus_on) return;
    for (int j = 0; j < s_nlook; j++) {
        Agent* o = &L->ag[s_look0 + j];
        if (!o->look_on) continue;
        o->react = (u8)(kind == LIFE_CHEER ? RE_CHEER : kind == LIFE_GASP ? RE_GASP : RE_APPLAUSE);
        o->react_delay = rng_range(&s_rng, 0.0f, kind == LIFE_GASP ? 0.12f : 0.35f);
        o->react_t = kind == LIFE_CHEER ? rng_range(&s_rng, 1.8f, 2.6f) : kind == LIFE_GASP ? 1.5f : rng_range(&s_rng, 2.2f, 3.0f);
        o->t = rng_range(&s_rng, 0, 1);
    }
}

// ================================================================ draw

static PebAnim anim_of(const Agent* a, PebFace* face) {
    *face = a->face;
    switch (a->kind) {
        case AK_SIT: case AK_LIE: return PEB_SIT;
        case AK_SWIM: return PEB_SWIM;
        case AK_FISH: *face = FACE_HAPPY; return PEB_PUSH;
        case AK_JOG: return a->speed > 0.5f ? PEB_RUN : PEB_IDLE;
        case AK_CREW: return a->lean > 0.15f ? PEB_PUSH : PEB_IDLE;
        case AK_LOOK:
            if (a->react_delay <= 0 && a->react_t > 0) {
                u32 h = hash2((u32)(a - L->ag), 3);
                if (a->react == RE_CHEER) { *face = FACE_GRIN; return (h & 3) == 0 ? PEB_WAVE : PEB_CHEER; }
                if (a->react == RE_APPLAUSE) { *face = FACE_HAPPY; return (h & 1) ? PEB_WAVE : PEB_CHEER; }
                if (a->react == RE_GASP) { *face = FACE_SURPRISED; return (h % 3 == 0 && a->react_t < 1.1f) ? PEB_SAD : PEB_IDLE; }
            }
            return PEB_IDLE;
        default: break;
    }
    if (a->wave_t > 0) return PEB_WAVE;
    // turning round on the spot takes steps too
    return a->speed > 0.12f || a->turn > 0.7f ? PEB_WALK : PEB_IDLE;
}

static GXColor dot_col(GXColor c, float shade) {
    GXColor lit = color_lerp(g_wp.terr_shadow, g_wp.terr_lit, 0.35f + 0.5f * shade);
    return rgb((u8)(c.r * lit.r / 255), (u8)(c.g * lit.g / 255), (u8)(c.b * lit.b / 255));
}

// where a person's feet rest, for shadows
static float rest_y(const Agent* a) {
    if (a->kind == AK_SIT || a->kind == AK_LIE) {
        u8 k = L->seat[a->seat].kind;
        return k == SK_TOWEL || k == SK_MYTOWEL ? a->y - 0.03f : world_island_height(a->x, a->z);
    }
    return a->y;
}

static bool on_deck(const Agent* a) {
    if (a->kind == AK_WALK || a->kind == AK_FOLLOW || a->kind == AK_JOG) return (L->node[a->from].flags & NF_DECK) || (L->node[a->to].flags & NF_DECK);
    if (a->seat >= 0) { u8 k = L->seat[a->seat].kind; return k == SK_BALCONY || k == SK_RAIL; }
    return a->kind == AK_LOOK;
}

// re-pose mask: a pose a frame or three old cannot be told apart far away or at rest
static u32 fig_every(const Agent* a, float d, bool near) {
    bool still = a->speed < 0.05f && a->react_t <= 0 && a->wave_t <= 0 && a->kind != AK_SWIM && a->kind != AK_CREW;
    if (near) return (still && d > 6) || d > 9 ? 1 : 0;
    if (still || d > 50) return 3;
    return d > 22 ? 1 : 0;
}

// the detail level for someone this tall on screen, and the best one that still fits
static int real_lod(const Agent* a) { return a->tall >= PX_FULL * (a->was_real && a->lod == 0 ? PX_KEEP : 1) ? 0 : 1; }

// an onlooker between the camera and the game, or one the bottom of the picture would cut in half
static bool in_the_way(const Agent* a, const Camera* cam) {
    float ca = fatan2(cam->eye.x - s_focus.x, cam->eye.z - s_focus.z), pa = fatan2(a->x - s_focus.x, a->z - s_focus.z);
    if (fabsf(wrap_pi(pa - ca)) < 0.9f && v3_dist_xz(cam->eye, s_focus) < s_focus_r + 12) return true;
    if (a->tall < 80) return false;
    float x, y, vx, vy, vw, vh;
    gfx_viewport_get(&vx, &vy, &vw, &vh);
    return !gfx_project(v3(a->x, a->y + 0.1f, a->z), &x, &y) || y > vy + vh;
}

// the fixed costs of everything else come off the people's budget first
static void draw_people(int det, float lk, const Camera* cam, u32 fixed_t, int fixed_d, V3 sun, float sun_k, u32* out_t, int* out_d) {
    int nv = 0;
    s_nsk = 0;
    float vh;
    gfx_viewport_get(NULL, NULL, NULL, &vh);
    float kpx = vh * 0.5f / tanf(cam->fovy * PI_F / 360.0f), small = 1.0f / sqrtf(lk);
    V3 fw = v3_norm(v3_sub(cam->target, cam->eye));
    // whoever is in the way is settled at a cut and stays settled while the camera glides
    static V3 last_eye, last_fw;
    bool cut = v3_dist(last_eye, cam->eye) > 1.2f || v3_dot(last_fw, fw) < 0.96f || !s_focus_seen;
    last_eye = cam->eye;
    last_fw = fw;
    s_focus_seen = true;
    for (int i = 0; i < s_nag; i++) {
        Agent* a = &L->ag[i];
        a->seen = 0;
        a->tier = 3;
        a->shadow = 0;
        a->sk = -1;
        if (!agent_active(a)) { a->fslot = -1; continue; }
        V3 c = v3(a->x, a->y + 0.5f, a->z);
        a->tall = kpx / maxf(v3_dot(v3_sub(c, cam->eye), fw), 0.3f);
        a->dist = v3_dist(c, cam->eye);
        if (a->kind == AK_LOOK && cut) a->aside = in_the_way(a, cam);
        if (a->tall < PX_DOT * small || !wr_visible(c, 0.8f)) { a->fslot = -1; continue; }
        if (a->kind == AK_LOOK && a->aside) continue;
        int k = nv++;
        while (k > 0 && L->vd[k - 1] < a->tall) { L->vd[k] = L->vd[k - 1]; L->vis[k] = L->vis[k - 1]; k--; }
        L->vd[k] = a->tall;
        L->vis[k] = (u16)i;
        a->seen = 1;
    }
    u32 bt = BUDGET_T[det] < (u32)s_room ? BUDGET_T[det] : (u32)s_room;
    int bd = BUDGET_D[det];
    // every visible person as a figure or a dot within slot and budget limits, the tallest first
    int nA = 0, nB = 0, ndot = 0;
    for (int k = 0; k < nv; k++) {
        Agent* a = &L->ag[L->vis[k]];
        if (a->tall >= PX_FIGA * small * (a->fig ? PX_KEEP : 1) && nA < FIGA_CHUNKS * FIGA_PER) { a->tier = 1; nA++; }
        else if (a->tall >= PX_FIGB * small && nB < FIGB_CHUNKS * FIGB_PER) { a->tier = 2; nB++; }
        else { a->tier = 4; ndot++; }
        a->fig = a->tier == 1;
    }
    u32 tA = s_cutA[0].ntris, tB = s_cutB[0].ntris;
    // blobs (2 triangles each) and dots (4) are drawn by the caller but budgeted here
    #define FIG_T() ((u32)nA * tA + (u32)((nB + CUT_B - 1) / CUT_B) * tB)
    #define FIG_D() ((nA + FIGA_PER - 1) / FIGA_PER + (nB + FIGB_PER - 1) / FIGB_PER)
    #define COST_T() (fixed_t + FIG_T() + (u32)ndot * 4 + (u32)(nA + nB) * 2)
    #define COST_D() (fixed_d + FIG_D() + (ndot ? 1 : 0))
    // the nearest get their faces first: from the back, the middle distance makes do with the plainer figure
    u32 face_t = 0;
    for (int k = 0; k < nv && k < REAL_N[det] && L->vd[k] >= PX_REAL * small && face_t < bt / 2; k++) face_t += L->ag[L->vis[k]].cost_t[1] - tA;
    for (int k = nv - 1; k >= 0 && COST_T() + face_t > bt && nB < FIGB_CHUNKS * FIGB_PER && L->vd[k] < PX_REAL * small; k--) {
        Agent* a = &L->ag[L->vis[k]];
        if (a->tier == 1) { a->tier = 2; nA--; nB++; }
    }
    // still over: a plainer figure beats a dot, however tall
    for (int k = nv - 1; k >= 0 && COST_T() > bt && nB < FIGB_CHUNKS * FIGB_PER; k--) {
        Agent* a = &L->ag[L->vis[k]];
        if (a->tier == 1) { a->tier = 2; nA--; nB++; }
    }
    // over budget (a wide aerial): far figures become dots, the farthest dots drop out
    for (int k = nv - 1; k >= 0 && (COST_T() > bt || COST_D() > bd); k--) {
        Agent* a = &L->ag[L->vis[k]];
        if (a->tier == 2) { a->tier = 4; nB--; ndot++; }
        else if (a->tier == 1) { a->tier = 4; nA--; ndot++; }
    }
    for (int k = nv - 1; k >= 0 && COST_T() > bt; k--) {
        Agent* a = &L->ag[L->vis[k]];
        if (a->tier == 4) { a->tier = 3; a->seen = 0; ndot--; }
    }
    u32 t_used = COST_T(), real_t = 0;
    int d_used = COST_D(), real_d = 0;
    // anyone tall enough to have a face is a real character while the budgets hold, the closest in full detail
    int nreal = 0;
    float ms = 0;
    for (int pass = 0; pass < 2 && !s_force_fig; pass++)
        for (int k = 0; k < nv; k++) {
            Agent* a = &L->ag[L->vis[k]];
            if (a->tall < PX_REAL * small * (a->was_real ? PX_KEEP : 1)) continue;
            // a newcomer needs room for its first, dearer draw
            float extra = a->was_real ? 0 : 0.04f, room = REAL_MS[det] + (a->was_real ? 0.03f : 0);
            if (!pass) {
                if (a->tier != 1 || nreal >= REAL_N[det]) continue;
                int lod = 1;
                for (; lod <= 2; lod++)
                    if (t_used + a->cost_t[lod] - tA <= bt && d_used + a->cost_d[lod] <= bd && ms + PEB_MS[lod] + extra <= room) break;
                if (lod > 2) continue;
                a->tier = 0;
                a->want = (u8)real_lod(a);
                a->lod = (u8)lod;
                t_used += a->cost_t[lod] - tA;
                d_used += a->cost_d[lod];
                ms += PEB_MS[lod];
                nreal++;
            } else if (a->tier == 0 && a->want == 0 && a->lod == 1) {
                u32 dt = a->cost_t[0] - a->cost_t[1];
                int dd = a->cost_d[0] - a->cost_d[1];
                if (t_used + dt > bt || d_used + dd > bd || ms + PEB_MS[0] - PEB_MS[1] > room) continue;
                a->lod = 0;
                t_used += dt;
                d_used += dd;
                ms += PEB_MS[0] - PEB_MS[1];
            }
        }
    for (int k = 0; k < nv; k++) {
        const Agent* a = &L->ag[L->vis[k]];
        if (a->tier) continue;
        real_t += a->cost_t[a->lod];
        real_d += a->cost_d[a->lod];
    }
    u64 tr0 = gettime();
    for (int i = 0; i < s_nag; i++) L->ag[i].was_real = L->ag[i].tier == 0;
    for (int k = 0; k < nv; k++) {
        Agent* a = &L->ag[L->vis[k]];
        if (a->tier != 0) continue;
        PebPose pose;
        pose_reset(&pose);
        pose.anim = anim_of(a, &pose.face);
        pose.t = a->t;
        pose.speed = maxf(a->speed, minf(a->turn * 0.22f, 0.5f));
        pose.look_x = a->look_x;
        pose.look_y = a->look_y;
        pose.lean = a->lean;
        pose.seat_h = seat_height(a);
        Mtx m;
        mtx_trs(m, v3(a->x, a->y, a->z), a->yaw, v3(1, 1, 1));
        peb_draw_lod(&a->peb, &pose, m, a->lod);
    }
    s_ms_real = lerpf(s_ms_real, ticks_to_microsecs(gettime() - tr0) / 1000.0f, 0.3f);
    // stable slots: a kept slot may skip a re-pose and keeps its colours
    u64 tf0 = gettime();
    int na = 0, nb = 0;
    for (int k = 0; k < nv; k++) {
        Agent* a = &L->ag[L->vis[k]];
        na += a->tier == 1;
        nb += a->tier == 2;
    }
    // no gaps between the slots in use, so no batch draws an empty one
    int rangeA = na, rangeB = nb;
    u8 takenA[FIGA_CHUNKS * FIGA_PER], takenB[FIGB_CHUNKS * FIGB_PER];
    memset(takenA, 0, sizeof takenA);
    memset(takenB, 0, sizeof takenB);
    const int NA = FIGA_CHUNKS * FIGA_PER;
    for (int k = 0; k < nv; k++) {
        Agent* a = &L->ag[L->vis[k]];
        int fs = a->fslot;
        bool keep = (a->tier == 1 && fs >= 0 && fs < rangeA && !takenA[fs]) || (a->tier == 2 && fs >= NA && fs - NA < rangeB && !takenB[fs - NA]);
        if (!keep) { a->fslot = -1; continue; }
        if (a->tier == 1) takenA[fs] = 1;
        else takenB[fs - NA] = 1;
    }
    int fa = 0, fb = 0;
    for (int k = 0; k < nv; k++) {
        Agent* a = &L->ag[L->vis[k]];
        if ((a->tier != 1 && a->tier != 2) || a->fslot >= 0) continue;
        if (a->tier == 1) { while (takenA[fa]) fa++; takenA[fa] = 1; a->fslot = (s16)fa; }
        else { while (takenB[fb]) fb++; takenB[fb] = 1; a->fslot = (s16)(NA + fb); }
    }
    PartT parts[PA_COUNT];
    float fms = 0;
    for (int k = 0; k < nv; k++) {
        Agent* a = &L->ag[L->vis[k]];
        if (a->tier != 1 && a->tier != 2) continue;
        const Dyn* d = a->tier == 1 ? s_figA[a->fslot / FIGA_PER] : s_figB[(a->fslot - NA) / FIGB_PER];
        int sl = a->tier == 1 ? a->fslot % FIGA_PER : (a->fslot - NA) % FIGB_PER;
        a->kept = d->owner[sl] == (s16)(a - L->ag) && d->live[sl];
    }
    // newcomers first, then the others from where the last frame ran out: nobody stands frozen at the end of the queue
    static u32 s_turn;
    u32 from = nv ? s_turn % (u32)nv : 0;
    for (int q = 0; q < nv * 2; q++) {
        int k = q < nv ? q : (int)((from + (u32)q) % (u32)nv);
        Agent* a = &L->ag[L->vis[k]];
        if ((a->tier != 1 && a->tier != 2) || a->kept != (q >= nv)) continue;
        bool A = a->tier == 1;
        int g = A ? a->fslot : a->fslot - NA, per = A ? FIGA_PER : FIGB_PER, sl = g % per;
        Dyn* d = A ? s_figA[g / per] : s_figB[g / per];
        s16 me = (s16)(a - L->ag);
        if (a->kept) {
            if ((s_frame + (u32)me) & fig_every(a, a->dist, A)) continue;
            if (fms > FIG_MS[det]) { s_turn = (u32)k; break; }
        }
        fms += A ? 0.012f : 0.0045f;
        Skel tmp;
        if (A) fig_parts_A(a, skel_get(a, &tmp), parts);
        else fig_parts_B(a, skel_get(a, &tmp), parts);
        dyn_write(d, sl, parts);
        dyn_colors(d, sl, me, a->col);
    }
    for (int i = 0; i < NA; i++) if (!takenA[i]) dyn_clear(s_figA[i / FIGA_PER], i % FIGA_PER);
    for (int i = 0; i < FIGB_CHUNKS * FIGB_PER; i++) if (!takenB[i]) dyn_clear(s_figB[i / FIGB_PER], i % FIGB_PER);
    int sa = na, sb = nb;
    s_ms_fig = lerpf(s_ms_fig, ticks_to_microsecs(gettime() - tf0) / 1000.0f, 0.3f);
    u64 ts0 = gettime();
    // true shadows for the nearest people in the sun, from the pose each was drawn in
    int nsh = 0;
    for (int k = 0; k < nv && nsh < SH_MAX && sun_k > 0; k++) {
        Agent* a = &L->ag[L->vis[k]];
        float d = a->dist;
        if (a->tier > 2 || d > 16 * lk || a->kind == AK_SWIM || a->kind == AK_CREW || a->shade < 0.2f) continue;
        // the furniture under them has its own shadow
        if (a->kind == AK_SIT && L->seat[a->seat].kind == SK_LOUNGER) continue;
        Skel tmp;
        const Skel* s = skel_get(a, &tmp);
        float fade = 1 - smoothstep(12 * lk, 16 * lk, d);
        V3 n = on_deck(a) ? v3(0, 1, 0) : ground_normal(a->x, a->z);
        shadow_write(nsh, s, v3(a->x, rest_y(a), a->z), n, sun, sun_k * fade * (0.35f + 0.65f * a->shade));
        a->shadow = 1;
        nsh++;
    }
    for (int i = nsh; i < SH_MAX; i++) dyn_clear(s_shadow, i);
    s_nshadow = nsh;
    s_ms_sh = lerpf(s_ms_sh, ticks_to_microsecs(gettime() - ts0) / 1000.0f, 0.3f);
    // what was actually submitted: real characters plus the figure chunks in use
    nA = sa;
    nB = sb;
    *out_t = real_t + FIG_T();
    *out_d = real_d + FIG_D();
    #undef FIG_T
    #undef FIG_D
    #undef COST_T
    #undef COST_D
    s_nreal = nreal;
    s_nfa = sa;
    s_nfb = sb;
    s_ndot = ndot;
}

static void draw_towels(float lk, u32* tris, int* draws) {
    Mesh* m = s_towels[s_tod];
    if (!m || !m->ntris || !wr_visible(m->center, m->radius) || wr_dist(m->center) - m->radius > 70 * lk) return;
    Mtx id;
    mtx_identity(id);
    gfx_draw(m, id, WHITE);
    *tris += m->ntris;
    *draws += 1;
}

static void draw_boats(int det, float lk, u32* tris, int* draws) {
    static Mesh** const M[BOAT_COUNT] = {&s_ferry, &s_yacht, &s_yacht, &s_fisher};
    static const float FAR[BOAT_COUNT] = {420, 340, 340, 200};
    for (int i = 0; i < BOAT_COUNT; i++) {
        Boat* b = &s_boat[i];
        Mesh* m = *M[i];
        if (!b->vis || !m) continue;
        V3 c = v3(b->p.x, 1.5f, b->p.z);
        if (!wr_visible(c, 9) || wr_dist(c) > FAR[i] * (det ? lk : 1)) continue;
        Mtx mm;
        boat_mtx(b, i, mm);
        gfx_draw(m, mm, WHITE);
        *tris += m->ntris;
        *draws += 1;
    }
}

#define GULL_CLEAR 5.0f            // a flying gull's least distance from the camera
static void write_gulls(const Camera* cam, float lk) {
    PartT q[GP_COUNT];
    for (int i = 0; i < N_GULL; i++) {
        Gull* g = &s_gull[i];
        bool on = g->st != GS_NONE && v3_dist(g->p, cam->eye) < 60 * lk && wr_visible(g->p, 1.0f);
        if (!on) { dyn_clear(s_dGull, i); continue; }
        float cy = cosf(g->yaw), sy = sinf(g->yaw), cp = cosf(g->pitch), sp = sinf(g->pitch), cb = cosf(g->bank), sb = sinf(g->bank);
        // body frame: yaw, then pitch (nose down positive), then bank
        V3 fwd = v3(sy * cp, -sp, cy * cp);
        V3 right0 = v3(cy, 0, -sy), up0 = v3_cross(fwd, right0);
        if (up0.y < 0) up0 = v3_scale(up0, -1);
        V3 right = v3_add(v3_scale(right0, cb), v3_scale(up0, sb)), up = v3_sub(v3_scale(up0, cb), v3_scale(right0, sb));
        float s = 0.42f;
        bool perched = g->st == GS_PERCH;
        // on the wing they swing round the lens instead of through it
        V3 off = v3_sub(g->p, cam->eye);
        float d = maxf(v3_len(off), 0.05f), wide = GULL_CLEAR * (1 - saturate(g->fold));
        V3 at = v3_add(cam->eye, v3_scale(off, sqrtf(d * d + wide * wide) / d));
        at.y = maxf(at.y, g->p.y);
        V3 body = v3_add(at, v3(0, perched ? 0.13f : 0, 0));
        part_frame(&q[GP_BODY], body, right, up, fwd, 0.17f * s, 0.15f * s, 0.42f * s);
        V3 hf = v3_add(v3_scale(fwd, cosf(g->head)), v3_scale(right, sinf(g->head)));
        V3 hr = v3_cross(up, hf);
        V3 hc = v3_add(body, v3_add(v3_scale(fwd, 0.34f * s), v3_scale(up, 0.12f * s)));
        part_frame(&q[GP_HEAD], hc, hr, up, hf, 0.12f * s, 0.12f * s, 0.13f * s);
        part_frame(&q[GP_BEAK], v3_add(hc, v3_scale(hf, 0.11f * s)), hr, up, hf, 0.035f * s, 0.035f * s, 0.14f * s);
        part_frame(&q[GP_TAIL], v3_add(body, v3_scale(fwd, -0.36f * s)), right, up, fwd, 0.14f * s, 0.1f * s, 0.2f * s);
        float flap = lerpf(0.1f + 0.05f * sinf(g->t * 2), sinf(g->t * 13.0f + i) * 0.75f, g->flap_k);
        float k = smoothstep(0, 1, g->fold);
        for (int w = 0; w < 2; w++) {
            float sg = w ? -1.0f : 1.0f, a2 = flap * 1.5f - 0.15f;
            // from spread to folded along the side with the tips crossing over the tail
            V3 out = v3_add(v3_scale(right, sg * cosf(flap)), v3_scale(up, sinf(flap)));
            V3 fold = v3_add(v3_scale(fwd, -0.95f), v3_add(v3_scale(right, sg * 0.25f), v3_scale(up, 0.12f)));
            V3 out2 = v3_add(v3_scale(right, sg * cosf(a2)), v3_add(v3_scale(up, sinf(a2)), v3_scale(fwd, -0.35f)));
            out = v3_norm(v3_lerp(out, fold, k));
            out2 = v3_norm(v3_lerp(out2, fold, k));
            V3 chord = v3_norm(v3_lerp(fwd, v3_add(v3_scale(up, 0.85f), v3_scale(right, sg * -0.2f)), k));
            V3 sh = v3_add(body, v3_add(v3_scale(right, sg * 0.05f * s), v3_add(v3_scale(up, 0.08f * s), v3_scale(fwd, 0.05f * s))));
            float span = lerpf(0.62f, 0.34f, k) * s;
            V3 nrm = v3_cross(chord, out);
            part_frame(&q[GP_WI0 + w], sh, out, nrm, chord, span, 1, lerpf(0.3f, 0.1f, k) * s);
            part_frame(&q[GP_WO0 + w], v3_add(sh, v3_scale(out, span)), out2, nrm, chord, lerpf(0.6f, 0.28f, k) * s, 1, lerpf(0.22f, 0.08f, k) * s);
        }
        part_frame(&q[GP_LEG], v3_add(body, v3_scale(up, -0.04f)), right, v3(0, 1, 0), fwd, 0.15f, perched ? 0.09f : 0.001f, 1);
        dyn_write(s_dGull, i, q);
    }
}

static void write_crabs(const Camera* cam, float lk) {
    PartT q[CP_COUNT];
    for (int i = 0; i < N_CRAB; i++) {
        Crab* c = &s_crab[i];
        bool on = c->on && c->dig < 0.98f && v3_dist(c->p, cam->eye) < 22 * lk && wr_visible(c->p, 0.5f);
        if (!on) { dyn_clear(s_dCrab, i); continue; }
        float s = 0.065f;
        V3 fwd = v3(sinf(c->yaw), 0, cosf(c->yaw)), right = v3(cosf(c->yaw), 0, -sinf(c->yaw)), up = v3(0, 1, 0);
        V3 o = v3_add(c->p, v3(0, 0.025f - c->dig * 0.08f, 0));
        part_frame(&q[CP_BODY], o, right, up, fwd, s, s * 0.5f, s);
        for (int l = 0; l < 6; l++) {
            float sg = l < 3 ? -1.0f : 1.0f, k = (float)(l % 3) - 1.0f;
            float swing = sinf(c->gait + l * 2.1f) * 0.35f;
            V3 root = v3_add(o, v3_add(v3_scale(right, sg * s * 0.8f), v3_add(v3_scale(fwd, k * s * 0.5f), v3_scale(up, s * 0.08f))));
            V3 dir = v3_norm(v3_add(v3_scale(right, sg), v3_add(v3_scale(fwd, k * 0.6f + swing), v3_scale(up, -0.45f))));
            part_seg(&q[CP_L0 + l], root, v3_add(root, v3_scale(dir, s * 1.3f)), 0.008f, 0.008f, up);
        }
        for (int w = 0; w < 2; w++) {
            float sg = w ? 1.0f : -1.0f;
            V3 cc = v3_add(o, v3_add(v3_scale(right, sg * s * 0.55f), v3_add(v3_scale(fwd, s * 0.95f), v3_scale(up, s * 0.12f))));
            part_frame(&q[CP_C0 + w], cc, right, up, fwd, s * 0.32f, s * 0.3f, s * 0.42f);
        }
        dyn_write(s_dCrab, i, q);
    }
}

static void write_flies(const Camera* cam, float lk) {
    PartT q[FP_COUNT];
    bool day = world_time() <= TIME_GOLDEN;
    for (int i = 0; i < N_FLY; i++) {
        Fly* f = &s_fly[i];
        bool on = day && v3_dist(f->p, cam->eye) < 18 * lk && wr_visible(f->p, 0.3f);
        if (!on) { dyn_clear(s_dFly, i); continue; }
        float s = 0.07f, flap = sinf(f->t * 24 + f->ph) * 1.1f;
        V3 fwd = v3(sinf(f->yaw), 0, cosf(f->yaw)), right = v3(cosf(f->yaw), 0, -sinf(f->yaw)), up = v3(0, 1, 0);
        for (int w = 0; w < 2; w++) {
            float sg = w ? -1.0f : 1.0f;
            V3 out = v3_add(v3_scale(right, sg * cosf(flap)), v3_scale(up, sinf(flap)));
            part_frame(&q[FP_W0 + w], f->p, out, v3_cross(fwd, out), fwd, s, 1, s);
        }
        part_frame(&q[FP_BODY], f->p, right, up, fwd, s, 1, s * 0.8f);
        dyn_write(s_dFly, i, q);
        // each butterfly keeps its own wing colour
        u8* C = s_dFly->m->clr + s_dFly->vbase[i] * 4;
        for (int v = 0; v < s_tFly->nv; v++, C += 4)
            if (s_tFly->role[v] == K_WING) { C[0] = f->col.r; C[1] = f->col.g; C[2] = f->col.b; }
    }
}

static void write_fish(const Camera* cam) {
    PartT q[XP_COUNT];
    for (int i = 0; i < N_FISH; i++) {
        Fish* f = &s_fish[i];
        if (!f->on || v3_dist(f->a, cam->eye) > 60) { dyn_clear(s_dFish, i); continue; }
        float s = saturate(f->t / f->dur);
        V3 dir = v3_norm(v3_sub(f->b, f->a)), right = v3(dir.z, 0, -dir.x);
        V3 p = v3_lerp(f->a, f->b, s);
        p.y = sinf(s * PI_F) * 0.55f + ws_wave(p.x, p.z) * 0.6f - 0.1f;
        float pitch = (0.5f - s) * 2.2f;
        V3 fwd = v3_add(v3_scale(dir, cosf(pitch)), v3(0, sinf(pitch), 0)), up = v3_cross(fwd, right);
        if (f->t > f->dur) part_frame(&q[XP_FISH], v3(p.x, -50, p.z), right, up, fwd, 0.001f, 0.001f, 0.001f);
        else part_frame(&q[XP_FISH], p, right, up, fwd, 0.03f, 0.09f, 0.16f);
        // splash crowns where it leaves and where it comes down: jets rise, spread and fall back
        bool out = f->t < f->dur * 0.5f;
        V3 sp = out ? f->a : f->b;
        float u = (out ? f->t : f->t - f->dur) / 0.7f;
        if (u < 0 || u > 1) part_frame(&q[XP_SPL], v3(sp.x, -50, sp.z), v3(1, 0, 0), v3(0, 1, 0), v3(0, 0, 1), 0.001f, 0.001f, 0.001f);
        else {
            float rr = 0.08f + 0.3f * sqrtf(u), hh = 0.26f * sinf(PI_F * sqrtf(u)) * (1 - 0.3f * u) + 0.001f;
            part_frame(&q[XP_SPL], v3(sp.x, ws_wave(sp.x, sp.z) * 0.6f - 0.02f, sp.z), v3(1, 0, 0), v3(0, 1, 0), v3(0, 0, 1), rr, hh, rr);
        }
        dyn_write(s_dFish, i, q);
    }
}

// rods for the anglers and lanterns for the night walkers, placed from each one's hand
static int write_carried(const Camera* cam, float lk, V3* lamp_p) {
    int nr = 0, nl = 0;
    bool lit = world_time() >= TIME_SUNSET;
    for (int k = 0; k < s_nag; k++) {
        Agent* a = &L->ag[k];
        if (!a->carry || !a->seen || a->tier > 2) continue;
        if (a->carry == CARRY_ROD ? nr >= N_ROD : (nl >= N_LANT || !lit)) continue;
        if (v3_dist(v3(a->x, a->y, a->z), cam->eye) > 45 * lk) continue;
        Skel tmp;
        const Skel s = *skel_get(a, &tmp);
        if (a->carry == CARRY_ROD) {
            PartT q[OP_COUNT];
            V3 h = v3_scale(v3_add(s.hand[0], s.hand[1]), 0.5f);
            V3 fw = v3(sinf(a->yaw), 0, cosf(a->yaw));
            V3 dir = v3_norm(v3_add(v3_scale(fw, 0.72f), v3(0, 0.7f, 0)));
            V3 base = v3_sub(h, v3_scale(dir, 0.25f)), tip = v3_add(h, v3_scale(dir, 1.75f));
            part_seg(&q[OP_ROD], base, tip, 0.016f, 0.016f, v3(cosf(a->yaw), 0, -sinf(a->yaw)));
            float bob = 0.04f * sinf(a->t * 1.3f);
            V3 w = v3(tip.x + fw.x * 0.5f, 0, tip.z + fw.z * 0.5f);
            w.y = ws_wave(w.x, w.z) + bob;
            // the line turns to face the camera so it never vanishes edge-on
            V3 ax = v3_norm(v3_sub(w, tip)), tc = v3_norm(v3_cross(ax, v3_sub(cam->eye, tip)));
            part_seg(&q[OP_LINE], tip, w, 0.012f, 0.012f, tc);
            dyn_write(s_dRod, nr, q);
            nr++;
        } else {
            V3 lp = v3(s.hand[0].x, s.hand[0].y - 0.13f, s.hand[0].z);
            PartT lq;
            part_frame(&lq, lp, v3(1, 0, 0), v3(0, 1, 0), v3(0, 0, 1), 0.045f, 0.1f, 0.045f);
            dyn_write(s_dLant, nl, &lq);
            lamp_p[nl] = v3(lp.x, lp.y + 0.05f, lp.z);
            nl++;
        }
    }
    for (int i = nr; i < N_ROD; i++) dyn_clear(s_dRod, i);
    for (int i = nl; i < N_LANT; i++) dyn_clear(s_dLant, i);
    return nl;
}

static void draw_dyn(Dyn* d, bool unlit, u32* tris, int* draws) {
    if (!dyn_any(d)) return;
    Mtx id;
    mtx_identity(id);
    if (unlit) gfx_draw_unlit(d->m, id, WHITE);
    else gfx_draw(d->m, id, WHITE);
    *tris += (u32)d->ntris;
    *draws += 1;
}

static void draw_batch(Dyn* d, const Cut* cut, int step, u32* tris, int* draws) {
    int n = d->nslot;
    while (n > 0 && !d->live[n - 1]) n--;
    if (!n) return;
    Mtx id;
    mtx_identity(id);
    const Cut* c = &cut[(n - 1) / step];
    Mesh m = *d->m;
    m.dl = c->dl; m.dl_size = c->size; m.ntris = c->ntris;
    gfx_draw(&m, id, WHITE);
    *tris += c->ntris;
    *draws += 1;
}

static u32 world_tris(void) {
    const u32* st = wr_stats();
    u32 n = 0;
    for (int i = 0; i < WS_COUNT; i++) n += st[i];
    return n;
}

void world_life_settle(void) { s_room_frame = 0xfffffff0u; }

// what this view may spend: the rest of the frame costs what it did last time, corrected by what is already drawn
static void find_room(void) {
    u32 fr = gfx_frame_count(), clut, d, now = world_tris();
    bool first = fr != s_room_frame;
    if (first) {
        bool on = fr == s_room_frame + 1;
        s_life_prev = on ? s_life_acc : 0;
        s_nview = on ? clampi(s_view, 1, 4) : 1;
        // nothing is known yet about a new scene's own cost: start small
        if (!on) { memset(s_world_view, 0, sizeof s_world_view); s_room = 4000; }
        s_room_age = on ? s_room_age + 1 : 0;
        // a cut: what the new view costs shows only after its first picture
        static V3 from, way;
        const Camera* cam = gfx_current_camera();
        V3 fw = v3_norm(v3_sub(cam->target, cam->eye));
        if (on && (v3_dist(from, cam->eye) > 1.8f || v3_dot(way, fw) < 0.96f)) { s_room = minf(s_room, 4000); s_room_age = 0; }
        from = cam->eye;
        way = fw;
        s_life_acc = 0;
        s_view = 0;
        s_room_frame = fr;
        s_scene = maxf((float)gfx_tris_last_frame() - s_life_prev, 0);
    }
    world_clutter_stats(&clut, &d);
    u32 *w = &s_world_view[clampi(s_view, 0, 3)], cost = (now > s_world_mark ? now - s_world_mark : now) + clut;
    s_scene += (float)cost - *w;
    *w = cost;
    s_view++;
    // an audience gathered round a game always has bodies, even when the scene fills the frame
    float least = s_focus_on ? 3000.0f : 1500.0f;
    float want = clampf((FRAME_TRI_CAP - s_scene) / s_nview, least / s_nview, (float)BUDGET_T[0]);
    if (want < s_room) s_room = want;
    else if (first) s_room = s_room_age == 1 ? want : approach(s_room, want, 3.0f);
}

void world_draw_life(void) {
    if (!s_ready || gfx_in_shadow_pass() || s_lab_off) return;
    // split screen rewrites the same figures for every view: the last one must be drawn first
    static u16 fence;
    gfx_fence_wait(fence);
    u64 t0 = gettime();
    int det = clampi(world_detail(), 0, 2);
    float lk = wr_lod();
    const Camera* cam = gfx_current_camera();
    s_eye = cam->eye;
    find_room();
    s_have_eye = true;
    s_undrawn = 0;
    s_tod = world_time();
    if (s_focus_on && !s_focus_placed) focus_place();
    u32 tris = 0;
    int draws = 0;
    gfx_cull(GX_CULL_BACK);
    draw_boats(det, lk, &tris, &draws);
    draw_towels(lk, &tris, &draws);
    // critters: written first so their cost is known before the people are budgeted
    u64 tc0 = gettime();
    Dyn* crit[4] = {s_dGull, s_dCrab, s_dFly, s_dFish};
    if (det < 2) {
        write_gulls(cam, lk);
        write_crabs(cam, lk);
        write_flies(cam, lk);
        write_fish(cam);
    } else {
        // one left over from a closer picture would hang in the air
        for (int i = 0; i < 4; i++)
            for (int s = 0; s < crit[i]->nslot; s++) dyn_clear(crit[i], s);
    }
    s_ms_crit = lerpf(s_ms_crit, ticks_to_microsecs(gettime() - tc0) / 1000.0f, 0.3f);
    u32 crit_t = 0;
    int crit_d = 0;
    for (int i = 0; i < 4; i++)
        if (dyn_any(crit[i])) { crit_t += (u32)crit[i]->ntris; crit_d++; }
    V3 sun;
    float sun_k = det < 2 ? sun_shadow(&sun) : 0;
    bool night = world_time() >= TIME_SUNSET;
    u32 fixed_t = tris + crit_t + (sun_k > 0 ? (u32)s_shadow->ntris : 0) + (u32)s_dRod->ntris + (night ? (u32)s_dLant->ntris + N_LANT * 4 : 0);
    int fixed_d = draws + crit_d + (sun_k > 0 ? 1 : 0) + 2 + (night ? 2 : 0);
    u32 pt = 0;
    int pd = 0;
    draw_people(det, lk, cam, fixed_t, fixed_d, sun, sun_k, &pt, &pd);
    V3 lamp_p[N_LANT];
    int nl = write_carried(cam, lk, lamp_p);
    // every dynamic mesh is written: flush them all, then draw
    for (int c = 0; c < FIGA_CHUNKS; c++) dyn_flush(s_figA[c]);
    for (int c = 0; c < FIGB_CHUNKS; c++) dyn_flush(s_figB[c]);
    for (int i = 0; i < 4; i++) dyn_flush(crit[i]);
    dyn_flush(s_dRod);
    dyn_flush(s_dLant);
    dyn_flush(s_shadow);
    GX_InvVtxCache();
    u32 dt = 0;
    int dd = 0;
    for (int c = 0; c < FIGA_CHUNKS; c++) draw_batch(s_figA[c], s_cutA, 1, &dt, &dd);
    for (int c = 0; c < FIGB_CHUNKS; c++) draw_batch(s_figB[c], s_cutB, CUT_B, &dt, &dd);
    gfx_cull(GX_CULL_NONE);
    wr_gull_light(true);
    draw_dyn(s_dGull, false, &tris, &draws);
    wr_gull_light(false);
    for (int i = 1; i < 4; i++) draw_dyn(crit[i], false, &tris, &draws);
    draw_dyn(s_dRod, false, &tris, &draws);
    if (nl) {
        draw_dyn(s_dLant, true, &tris, &draws);
        // a warm halo and a pool of light on the ground under each lantern
        GXColor lc = g_wp.lamp_col;
        wr_additive_begin();
        gfx_quads_begin(&g_tex_dot, nl * 2);
        for (int i = 0; i < nl; i++) {
            gfx_quad(lamp_p[i], 0.55f, 0.55f, 0, rgba(lc.r, lc.g, lc.b, 150));
            float gy = world_island_height(lamp_p[i].x, lamp_p[i].z);
            gfx_quad_ground(v3(lamp_p[i].x, gy + 0.04f, lamp_p[i].z), 1.3f, 1.3f, rgba(lc.r, lc.g, lc.b, 70));
        }
        gfx_quads_end();
        wr_additive_end();
        tris += (u32)nl * 4;
        draws += 1;
    }
    // cast shadows: coplanar pieces of one silhouette never darken twice (strict depth test)
    if (s_nshadow) {
        Mtx id;
        mtx_identity(id);
        gfx_blend(BLEND_ALPHA);
        GX_SetZMode(GX_TRUE, GX_LESS, GX_TRUE);
        gfx_draw_unlit(s_shadow->m, id, WHITE);
        gfx_depth(true, true);
        gfx_blend(BLEND_OFF);
    }
    gfx_cull(GX_CULL_BACK);
    // soft contact shadows under everyone drawn in 3d, fainter under the sun-shadowed
    int nb = 0;
    for (int k = 0; k < s_nag; k++) {
        Agent* a = &L->ag[k];
        if (a->seen && a->tier <= 2 && a->kind != AK_SWIM) nb++;
    }
    if (nb) {
        gfx_blend(BLEND_ALPHA);
        gfx_depth(true, false);
        gfx_quads_begin(&g_tex_dot, nb);
        for (int k = 0; k < s_nag; k++) {
            Agent* a = &L->ag[k];
            if (!a->seen || a->tier > 2 || a->kind == AK_SWIM) continue;
            bool flat = a->kind == AK_SIT || a->kind == AK_LIE;
            float r = flat ? 0.38f : 0.27f;
            float al = (0.35f + 0.65f * a->shade) * (a->shadow ? 0.32f : 0.55f);
            gfx_quad_ground(v3(a->x, rest_y(a) + 0.035f, a->z), r * 1.1f, r, rgba(20, 24, 60, (u8)(al * 150)));
        }
        gfx_quads_end();
        gfx_depth(true, true);
        gfx_blend(BLEND_OFF);
    }
    // far away: a shirt-coloured body and a head, as camera-facing sprites
    if (s_ndot) {
        gfx_blend(BLEND_ALPHA);
        // clear corners must not write depth, or whatever is drawn later leaves a box there
        gfx_alpha_cutout(true);
        gfx_quads_begin(&g_tex_dot, s_ndot * 2);
        int n = 0;
        for (int k = 0; k < s_nag && n < s_ndot; k++) {
            Agent* a = &L->ag[k];
            if (!a->seen || a->tier != 4) continue;
            float sit = a->kind == AK_SIT || a->kind == AK_LIE ? 0.55f : a->kind == AK_SWIM ? 0.25f : 1.0f;
            gfx_quad(v3(a->x, a->y + 0.38f * sit, a->z), 0.34f, 0.62f * sit, 0, dot_col(a->col[R_SHIRT], a->shade));
            gfx_quad(v3(a->x, a->y + 0.86f * sit, a->z), 0.3f, 0.3f, 0, dot_col(a->col[R_SKIN], a->shade));
            n++;
        }
        for (; n < s_ndot; n++) {
            gfx_quad(v3(0, -500, 0), 0.01f, 0.01f, 0, rgba(0, 0, 0, 0));
            gfx_quad(v3(0, -500, 0), 0.01f, 0.01f, 0, rgba(0, 0, 0, 0));
        }
        gfx_quads_end();
        gfx_alpha_cutout(false);
        gfx_blend(BLEND_OFF);
    }
    if (det) fence = gfx_fence();
    // everything life submitted in this view
    s_tris = pt + tris + (s_nshadow ? (u32)s_shadow->ntris : 0) + (u32)nb * 2 + (u32)s_ndot * 4;
    s_life_acc += s_tris;
    s_world_mark = world_tris();
    s_draws = (u32)(pd + draws) + (s_nshadow ? 1 : 0) + (nb ? 1 : 0) + (s_ndot ? 1 : 0);
    (void)dt;
    (void)dd;
    s_ms_frame_draw += ticks_to_microsecs(gettime() - t0) / 1000.0f;
}

// ================================================================ init and stats

static void onlookers_init(void) {
    s_look0 = s_nag;
    for (int i = 0; i < MAX_LOOK; i++)
        if (!agent_new(AK_LOOK, AREA_PLAZA, TOD_ALL)) break;
    s_nlook = s_nag - s_look0;
    // the skipper of the fishing boat
    agent_new(AK_CREW, AREA_SEA, TM | TD | TG);
}

void world_life_init(void) {
    if (s_ready) return;
    u64 t0 = gettime();
    u32 h0 = (u32)pi_heap_used();
    L = pi_alloc(sizeof(Life), 32, "island life");
    s_nnode = s_nobs = s_nsolid = s_nseat = s_nag = 0;
    build_graph();
    find_furniture();
    find_towel_spots();
    find_swim_spots();
    grid_build_obs();
    build_figure_meshes();
    build_shadow_mesh();
    boats_init();
    critters_init();
    populate();
    build_towels();
    onlookers_init();
    s_bytes = (u32)pi_heap_used() - h0;
    s_ready = true;
    for (int i = 0; i < s_nseat && test_get_int("life_debug", 0); i++)
        test_log("  seat %d kind %d at (%.1f, %.2f, %.1f) yaw %.2f used %x", i, L->seat[i].kind, L->seat[i].x, L->seat[i].y, L->seat[i].z, L->seat[i].yaw, L->seat[i].used);
    test_log("life: %d nodes, %d obstacles, %d solids, %d seats, %d people, %d perches, %d fishing spots, figure %d/%d tris, kept %u KB, init %.1fms",
             s_nnode, s_nobs, s_nsolid, s_nseat, s_nag, s_nperch, s_nfish_spot, s_tA->nt, s_tB->nt, (unsigned)(s_bytes / 1024),
             ticks_to_microsecs(gettime() - t0) / 1000.0f);
}

int world_life_population(void) {
    int n = 0;
    for (int i = 0; i < s_nag; i++) n += agent_active(&L->ag[i]);
    return n;
}

// ================================================================ lab scene (mode=life)

// modes: 0 still, 1 film, 2 map, 3 all figures, 4 onlookers, 5 follows a subject; A8 absolute heights
typedef struct { const char* name; V3 eye, target; float fov; s8 time; u8 mode; s8 detail; } LifeView;

#define A8 8
#define V_PLAZA {-26.4f, 1.6f, 9.6f}, {-21.5f, 0.6f, 1.5f}, 55
#define V_TOWN {-35.6f, 1.5f, 18.5f}, {-30.5f, 0.7f, 30.0f}, 55
#define V_BEACH {-8.0f, 2.0f, 40.5f}, {10.0f, 0.6f, 37.0f}, 55
#define V_PIER {64.5f, 1.6f, 40.3f}, {77.0f, 0.6f, 37.2f}, 55
#define V_MARINA {-21.5f, 3.4f, 30.8f}, {-28.0f, 0.6f, 40.0f}, 55
#define V_AERIAL {38, 62, 98}, {-2, 0, 18}, 52
#define V_PROM {30.5f, 1.5f, 38.3f}, {39.5f, 0.7f, 37.9f}, 55
static const LifeView VIEWS[] = {
    {"map_island", {0, 230, 4}, {0, 0, 3.9f}, 50, TIME_DAY, 2 | A8, 0},
    {"map_beach", {20, 80, 32}, {20, 0, 31.9f}, 50, TIME_DAY, 2 | A8, 0},
    {"plaza", V_PLAZA, TIME_MORNING, 0, 0},
    {"town_street", V_TOWN, TIME_MORNING, 0, 0},
    {"beach", V_BEACH, TIME_MORNING, 0, 0},
    {"pier", V_PIER, TIME_MORNING, 0, 0},
    {"marina", V_MARINA, TIME_MORNING, A8, 0},
    {"aerial", V_AERIAL, TIME_MORNING, A8, 0},
    {"plaza", V_PLAZA, TIME_DAY, 0, 0},
    {"town_street", V_TOWN, TIME_DAY, 0, 0},
    {"beach", V_BEACH, TIME_DAY, 0, 0},
    {"pier", V_PIER, TIME_DAY, 0, 0},
    {"marina", V_MARINA, TIME_DAY, A8, 0},
    {"aerial", V_AERIAL, TIME_DAY, A8, 0},
    {"cafe", {-27.5f, 1.6f, -3.0f}, {-20.5f, 0.6f, 1.5f}, 52, TIME_DAY, 0, 0},
    {"bench", {-48.7f, 1.2f, 14.5f}, {-50.75f, 0.45f, 16.1f}, 50, TIME_DAY, 0, 0},
    {"loungers", {12.0f, 2.6f, 30.0f}, {22.0f, 0.4f, 22.0f}, 55, TIME_DAY, A8, 0},
    {"angler", {75.2f, 2.9f, 37.4f}, {72.0f, 1.9f, 34.2f}, 50, TIME_DAY, A8, 0},
    {"butterflies", {-44.9f, 1.1f, 18.6f}, {-46.3f, 0.5f, 21.3f}, 45, TIME_DAY, 0, 0},
    {"crab", {0, 0, 0}, {0, 0, 0}, 30, TIME_DAY, 5, 0},
    {"gull_film", {0, 0, 0}, {0, 0, 0}, 50, TIME_DAY, 5, 0},
    {"fishing_boat", {0, 0, 0}, {0, 0, 0}, 32, TIME_DAY, 5, 0},
    {"ferry", {0, 0, 0}, {0, 0, 0}, 18, TIME_DAY, 5, 0},
    {"lagoon_film", {0, 0, 0}, {0, 0, 0}, 40, TIME_DAY, 5, 0},
    {"figures", V_PLAZA, TIME_DAY, 3, 0},
    {"split2", V_PLAZA, TIME_DAY, 0, 1},
    {"split4", V_PLAZA, TIME_DAY, 0, 2},
    {"promenade_film", V_PROM, TIME_DAY, 1, 0},
    {"onlookers", {76.0f, 4.4f, 48.4f}, {76.0f, 1.5f, 40.0f}, 55, TIME_DAY, 4 | A8, 0},
    {"plaza", V_PLAZA, TIME_GOLDEN, 0, 0},
    {"town_street", V_TOWN, TIME_GOLDEN, 0, 0},
    {"beach", V_BEACH, TIME_GOLDEN, 0, 0},
    {"pier", V_PIER, TIME_GOLDEN, 0, 0},
    {"marina", V_MARINA, TIME_GOLDEN, A8, 0},
    {"aerial", V_AERIAL, TIME_GOLDEN, A8, 0},
    {"promenade", V_PROM, TIME_GOLDEN, 0, 0},
    {"balconies", {-33.5f, 6.4f, 27.0f}, {-42.4f, 7.2f, 30.5f}, 50, TIME_GOLDEN, A8, 0},
    {"plaza", V_PLAZA, TIME_NIGHT, 0, 0},
    {"town_street", V_TOWN, TIME_NIGHT, 0, 0},
    {"beach", V_BEACH, TIME_NIGHT, 0, 0},
    {"pier", V_PIER, TIME_NIGHT, 0, 0},
    {"marina", V_MARINA, TIME_NIGHT, A8, 0},
    {"aerial", V_AERIAL, TIME_NIGHT, A8, 0},
    {"promenade", V_PROM, TIME_NIGHT, 0, 0},
};
#define NVIEWS ARRAY_LEN(VIEWS)
#define FILM_SHOTS 10
#define FILM_EVERY 18
static const char* TOD_NAME[TIME_COUNT] = {"morning", "day", "golden", "sunset", "night"};
static int s_vi, s_lf, s_cal;
static float s_lab_ms_sum, s_lab_ms_max;
static int s_lab_ms_n;
static u32 s_lab_tmax[3], s_lab_dmax[3], s_meas_t, s_meas_d;
static u32 s_on_t, s_on_d;
static float s_view_ms_max;

static LifeView s_scout[6];
static int s_nscout;
static const char* s_scout_name[6] = {"scout0", "scout1", "scout2", "scout3", "scout4", "scout5"};
#define VIEWP(i) (s_nscout ? &s_scout[(i)] : &VIEWS[(i)])
#define NVIEW() (s_nscout ? s_nscout : (int)NVIEWS)

static int s_lab_gull = -1;
static V3 s_lab_from, s_lab_at;

// cameras that follow something: set up on the view's first frame, moved on the later ones
static void lab_special(const LifeView* v, Camera* c) {
    const char* nm = v->name;
    V3 eye = v3(0, 10, 0), at = v3(0, 0, 0);
    if (!strcmp(nm, "crab")) {
        Crab* k = &s_crab[0];
        for (int i = 0; i < N_CRAB; i++) if (s_crab[i].on && s_crab[i].st != CS_HIDDEN) { k = &s_crab[i]; break; }
        at = k->p;
        float sy = sea_yaw(at.x, at.z, 6);
        eye = v3(at.x - sinf(sy) * 3.2f, at.y + 0.9f, at.z - cosf(sy) * 3.2f);
    } else if (!strcmp(nm, "gull_film")) {
        // walk the camera up to a gull on a post until it takes off
        if (s_lf == 0) {
            s_lab_gull = -1;
            for (int i = 0; i < N_GULL && s_lab_gull < 0; i++)
                if (s_gull[i].st == GS_PERCH && s_perch[s_gull[i].perch].kind == 0) s_lab_gull = i;
            if (s_lab_gull < 0) s_lab_gull = 0;
            s_gull[s_lab_gull].timer = 60;
            s_lab_at = s_gull[s_lab_gull].p;
            float sy = sea_yaw(s_lab_at.x, s_lab_at.z, 8);
            s_lab_from = v3(s_lab_at.x - sinf(sy) * 7.5f, s_lab_at.y + 0.3f, s_lab_at.z - cosf(sy) * 7.5f);
        }
        float k = minf(s_lf / 90.0f, 1.0f);
        eye = v3_lerp(s_lab_from, s_lab_at, k * 0.75f);
        at = s_gull[s_lab_gull].st == GS_PERCH ? s_lab_at : v3_lerp(s_lab_at, s_gull[s_lab_gull].p, 0.6f);
    } else if (!strcmp(nm, "fishing_boat")) {
        at = v3_add(s_boat[BOAT_FISHER].p, v3(0, 0.8f, 0));
        eye = v3(at.x - 9, 5.5f, at.z + 13);
    } else if (!strcmp(nm, "ferry")) {
        at = v3_add(s_boat[BOAT_FERRY].p, v3(0, 1.5f, 0));
        eye = v3(83, 3.2f, 40);
    } else if (!strcmp(nm, "lagoon_film")) {
        // a jump staged in the first open water about ten metres out, so the film can judge it
        eye = v3(72, 3.2f, 35.2f);
        at = v3(61, -1.6f, 23);
        if (s_lf == 0) {
            for (int i = 0; i < N_FISH; i++) { s_fish[i].on = false; s_fish[i].cd = 30; }
            V3 dir = v3_norm(v3(at.x - eye.x, 0, at.z - eye.z));
            for (float d = 7; d < 24; d += 0.5f) {
                V3 q = v3(eye.x + dir.x * d, 0, eye.z + dir.z * d);
                if (world_island_height(q.x, q.z) > -1.0f) continue;
                Fish* f = &s_fish[0];
                f->a = q;
                f->b = v3(q.x + dir.z * 1.2f, 0, q.z - dir.x * 1.2f);
                f->t = -0.45f;
                f->dur = 0.7f;
                f->on = true;
                break;
            }
        }
    }
    *c = (Camera){eye, at, {0, 1, 0}, v->fov, 0.1f, 900};
}

static void lab_camera(const LifeView* v, Camera* c) {
    if ((v->mode & 7) == 5) { lab_special(v, c); return; }
    *c = (Camera){v->eye, v->target, {0, 1, 0}, v->fov, 0.1f, 600};
    if ((v->mode & 7) == 2) {
        c->up = v3(0, 0, -1);
        return;
    }
    if (v->mode & A8) return;
    c->eye.y += maxf(world_island_height(c->eye.x, c->eye.z), 0.2f);
    c->target.y += maxf(world_island_height(c->target.x, c->target.z), 0.0f);
}

// runs life forward off screen, as if the island were being looked at
static void lab_tick(void) {
    s_undrawn = 0;
    world_life_update();
}

// films want walkers in frame and night views a lantern: run the crowd forward until there is
static void lab_wait_busy(const LifeView* v, int need, bool lantern, float range) {
    V3 f = v3_norm(v3_sub(v->target, v->eye));
    f.y = 0;
    f = v3_norm(f);
    for (int step = 0; step < 5000; step++) {
        int n = 0;
        for (int i = 0; i < s_nag; i++) {
            Agent* a = &L->ag[i];
            if (!agent_active(a) || a->speed < 0.3f || (lantern && a->carry != CARRY_LANTERN)) continue;
            V3 d = v3(a->x - v->eye.x, 0, a->z - v->eye.z);
            float dl = v3_len(d);
            if (dl > 2.5f && dl < range && v3_dot(f, d) / dl > (lantern ? 0.75f : 0.86f)) n++;
        }
        if (n >= need) { test_log("life lab: %s busy after %d steps", v->name, step); return; }
        lab_tick();
    }
    test_log("life lab: %s never got busy", v->name);
}

static bool lab_skip(int i) {
    const char* only = test_get("life_only", "");
    if (!only[0]) return false;
    char n[64];
    snprintf(n, sizeof n, "%s_%s", TOD_NAME[VIEWP(i)->time], VIEWP(i)->name);
    return !strstr(n, only);
}


static void lab_enter(void) {
    s_nscout = 0;
    for (int i = 0; i < 6; i++) {
        char key[16];
        snprintf(key, sizeof key, "life_cam%d", i);
        const char* v = test_get(key, "");
        LifeView* sv = &s_scout[s_nscout];
        int tod = 1;
        float fov = 50;
        if (v[0] && sscanf(v, "%f,%f,%f,%f,%f,%f,%d,%f", &sv->eye.x, &sv->eye.y, &sv->eye.z, &sv->target.x, &sv->target.y, &sv->target.z, &tod, &fov) >= 7) {
            sv->name = s_scout_name[i];
            sv->fov = fabsf(fov);
            sv->time = (s8)tod;
            sv->mode = fov < 0 ? A8 : 0;
            sv->detail = 0;
            s_nscout++;
        }
    }
    s_vi = 0;
    s_lf = 0;
    s_cal = 0;
    while (s_vi < NVIEW() && lab_skip(s_vi)) s_vi++;
    world_set_detail(0);
    world_set_time_now(s_vi < NVIEW() ? (TimeOfDay)VIEWP(s_vi)->time : TIME_DAY);
    audio_ambience(AMB_PLAZA, false);
    // let the walkers spread out before the first picture
    for (int i = 0; i < 900; i++) lab_tick();
}

// calibration: every member of the cast drawn alone at each lod; the heaviest sets the budget
#define CAL_N 24
#define CAL_FRAMES (1 + CAL_N * 3)
static u32 s_cal_base_t, s_cal_base_d, s_cal_max_t[3], s_cal_max_d[3], s_cal_sum_t[3], s_cal_base_max_t[3];
static int s_cal_base_max_d[3], s_cal_over;
static float s_cal_ms[3];

static void lab_calibrate(void) {
    Camera c = {{0, 1.5f, -6}, {0, 0.6f, 0}, {0, 1, 0}, 50, 0.1f, 100};
    gfx_camera(&c);
    int prev = s_cal - 1;
    if (prev == 0) { s_cal_base_t = gfx_tris_last_frame(); s_cal_base_d = gfx_draws_last_frame(); }
    if (prev >= 1) {
        int l = (prev - 1) / CAL_N;
        u32 t = gfx_tris_last_frame() - s_cal_base_t, d = gfx_draws_last_frame() - s_cal_base_d;
        if (t > s_cal_max_t[l]) s_cal_max_t[l] = t;
        const Peb* g = peb_guest(((prev - 1) % CAL_N) % peb_guest_count());
        u16 ct[3];
        u8 cd[3];
        peb_cost(g, ct, cd);
        u32 vt = (u32)ct[l] - PEB_BASE_T[l];
        int vd = cd[l] - PEB_BASE_D[l];
        if (t - vt > s_cal_base_max_t[l]) s_cal_base_max_t[l] = t - vt;
        if ((int)d - vd > s_cal_base_max_d[l]) s_cal_base_max_d[l] = (int)d - vd;
        if (t > ct[l] || (int)d > cd[l]) s_cal_over++;
        if (test_get_int("life_calib", 0))
            test_log("  cal lod %d guest %d: %u tris %u draws, estimate %u tris %u draws", l, (prev - 1) % CAL_N, (unsigned)t, (unsigned)d, (unsigned)ct[l], (unsigned)cd[l]);
        if (d > s_cal_max_d[l]) s_cal_max_d[l] = d;
        s_cal_sum_t[l] += t;
    }
    if (s_cal >= 1 && s_cal < CAL_FRAMES) {
        int l = (s_cal - 1) / CAL_N, k = (s_cal - 1) % CAL_N;
        PebPose pose;
        pose_reset(&pose);
        pose.anim = PEB_WALK;
        pose.speed = 0.8f;
        Mtx m;
        mtx_trs(m, v3(0, 0, 0), 0, v3(1, 1, 1));
        u64 t0 = gettime();
        peb_draw_lod(peb_guest(k % peb_guest_count()), &pose, m, l);
        s_cal_ms[l] = maxf(s_cal_ms[l], ticks_to_microsecs(gettime() - t0) / 1000.0f);
    }
    if (s_cal == CAL_FRAMES)
        for (int l = 0; l < 3; l++) {
            test_log("life calibrate lod %d: max %u tris %u draws, avg %u tris, max %.3fms per peb; base needs %u tris %d draws (have %u %u), cpu budget %.3fms", l,
                     (unsigned)s_cal_max_t[l], (unsigned)s_cal_max_d[l], (unsigned)(s_cal_sum_t[l] / CAL_N), s_cal_ms[l], (unsigned)s_cal_base_max_t[l],
                     s_cal_base_max_d[l], (unsigned)PEB_BASE_T[l], (unsigned)PEB_BASE_D[l], PEB_MS[l]);
        }
    if (s_cal == CAL_FRAMES) test_expect(s_cal_over == 0, "life: %d real characters cost more than their estimate", s_cal_over);
    s_cal++;
}

static void lab_overlay(void) {
    gfx_depth(false, false);
    gfx_blend(BLEND_ALPHA);
    gfx_quads_begin(&g_tex_dot, s_nnode + s_nseat + s_nobs + s_nperch);
    for (int i = 0; i < s_nnode; i++) {
        Node* n = &L->node[i];
        GXColor c = (n->flags & NF_VIEW) ? rgb(255, 60, 200) : n->area == AREA_SHORE ? rgb(60, 255, 90) : n->area == AREA_TRAIL ? rgb(255, 150, 40) : rgb(255, 240, 0);
        gfx_quad_ground(v3(n->x, n->y + 0.2f, n->z), 0.45f, 0.45f, c);
    }
    for (int i = 0; i < s_nseat; i++) {
        Seat* s = &L->seat[i];
        gfx_quad_ground(v3(s->x, s->y + 0.2f, s->z), 0.35f, 0.35f, s->kind == SK_SWIM ? rgb(0, 60, 255) : rgb(0, 220, 255));
    }
    for (int i = 0; i < s_nobs; i++) {
        Obs* o = &L->obs[i];
        gfx_quad_ground(v3(o->x, 6, o->z), o->r, o->r, rgba(255, 40, 40, 160));
    }
    for (int i = 0; i < s_nperch; i++) gfx_quad_ground(v3_add(s_perch[i].p, v3(0, 0.3f, 0)), 0.4f, 0.4f, rgb(255, 255, 255));
    gfx_quads_end();
    gfx_blend(BLEND_OFF);
    gfx_depth(true, true);
}

static Mesh* s_lab_table;

static void lab_scene(const Camera* c, int mode) {
    gfx_camera(c);
    world_draw_sky();
    world_draw_island();
    if ((mode & 7) == 4) {
        if (!s_lab_table) {
            GXColor top = rgb(58, 120, 150), rim = rgb(236, 232, 222), leg = rgb(70, 74, 80);
            mb_begin(0);
            wb_box(v3(0, 0.78f, 0), v3(2.4f, 0.08f, 4.4f), 0, top);
            for (int s = -1; s <= 1; s += 2) {
                wb_box(v3(s * 1.24f, 0.86f, 0), v3(0.1f, 0.12f, 4.5f), 0, rim);
                wb_box(v3(0, 0.86f, s * 2.24f), v3(2.4f, 0.12f, 0.1f), 0, rim);
                for (int t = -1; t <= 1; t += 2) wb_box(v3(s * 1.0f, 0.38f, t * 1.9f), v3(0.12f, 0.76f, 0.12f), 0, leg);
            }
            s_lab_table = mb_end();
        }
        Mtx m;
        V3 e = g_spot[SPOT_PIER_END];
        mtx_trs(m, v3(e.x, PIER_Y, e.z), PI_F * 0.5f, v3(1, 1, 1));
        gfx_draw(s_lab_table, m, WHITE);
    }
    world_draw_sea(0);
    if ((mode & 7) == 2) lab_overlay();
}

static void lab_next(void) {
    s_lf = 0;
    const LifeView* pv = VIEWP(s_vi);
    if ((pv->mode & 7) == 1 || (pv->mode & 7) == 4) test_log("life view %s: worst frame %.3fms", pv->name, s_view_ms_max);
    s_view_ms_max = 0;
    world_life_focus(v3(0, 0, 0), 0);
    int prev = s_vi;
    s_vi++;
    while (s_vi < NVIEW() && lab_skip(s_vi)) s_vi++;
    if (s_vi >= NVIEW()) {
        world_set_detail(0);
        test_log("life lab done: cpu avg %.3fms max %.3fms; life tris max %u/%u/%u draws max %u/%u/%u (detail 0/1/2); measured on-off max %u tris %u draws; kept %u KB",
                 s_lab_ms_n ? s_lab_ms_sum / s_lab_ms_n : 0.0f, s_lab_ms_max, (unsigned)s_lab_tmax[0], (unsigned)s_lab_tmax[1], (unsigned)s_lab_tmax[2],
                 (unsigned)s_lab_dmax[0], (unsigned)s_lab_dmax[1], (unsigned)s_lab_dmax[2], (unsigned)s_meas_t, (unsigned)s_meas_d, (unsigned)(s_bytes / 1024));
        // determinism: the crowd's state after the whole tour
        for (int i = 0; i < s_nag; i++) {
            test_digest_f32(L->ag[i].x);
            test_digest_f32(L->ag[i].z);
        }
        test_finish(true, NULL);
        return;
    }
    if (VIEWP(s_vi)->time != VIEWP(prev)->time) {
        test_exempt_frame();
        world_set_time_now((TimeOfDay)VIEWP(s_vi)->time);
    }
}

static void lab_draw(void) {
    if (s_cal <= CAL_FRAMES) { lab_calibrate(); return; }
    if (s_vi >= NVIEW()) { test_finish(true, NULL); return; }
    const LifeView* v = VIEWP(s_vi);
    int mode = v->mode & 7;
    if (s_lf == 0) {
        world_set_detail(v->detail);
        if (mode == 1) { test_exempt_frame(); lab_wait_busy(v, 3, false, 14); }
        if (v->time == TIME_NIGHT && mode == 0 && !(v->mode & A8)) { test_exempt_frame(); lab_wait_busy(v, 1, true, 20); }
        if (mode == 4) {
            V3 e = g_spot[SPOT_PIER_END];
            world_life_focus(v3(e.x, PIER_Y, e.z), 3.5f);
        }
    }
    Camera c;
    lab_camera(v, &c);
    s_force_fig = mode == 3;
    // frame 5 draws without life so the next frame can measure what life itself costs
    s_lab_off = s_lf == 5 && mode != 1 && mode != 4;
    if (v->detail >= 1) {
        // split screen: the same view in each pane, the budget is per view
        int panes = v->detail == 1 ? 2 : 4;
        for (int p = 0; p < panes; p++) {
            float w = panes == 2 ? UI_W : UI_W * 0.5f, h = UI_H * 0.5f;
            float x = panes == 2 ? 0 : (p & 1) * w, y = panes == 2 ? p * h : (p >> 1) * h;
            gfx_viewport(x, y, w, h);
            lab_scene(&c, v->mode);
        }
        gfx_viewport_full();
    } else {
        lab_scene(&c, v->mode);
    }
    s_lab_off = false;
    s_force_fig = false;
    if (!test_active()) return;
    float ms = s_ms_upd + s_ms_draw;
    if (s_lf > 2 && mode != 2 && s_lf != 5) {
        s_view_ms_max = maxf(s_view_ms_max, ms);
        s_lab_ms_sum += ms;
        s_lab_ms_n++;
        s_lab_ms_max = maxf(s_lab_ms_max, ms);
        int dl = clampi(v->detail, 0, 2);
        if (s_tris > s_lab_tmax[dl]) s_lab_tmax[dl] = s_tris;
        if (s_draws > s_lab_dmax[dl]) s_lab_dmax[dl] = s_draws;
    }
    char n[64];
    snprintf(n, sizeof n, "%s_%s", TOD_NAME[v->time], v->name);
    bool film5 = mode == 5 && strstr(v->name, "_film");
    int hold = mode == 1 ? 4 + FILM_SHOTS * FILM_EVERY : mode == 4 ? 300 : film5 ? 4 + 12 * 12 : 12;
    if (film5) {
        if (s_lf >= 4 && (s_lf - 4) % 12 == 0 && (s_lf - 4) / 12 < 12) {
            char f[96];
            snprintf(f, sizeof f, "%s_%02d", n, (s_lf - 4) / 12);
            test_shot(f);
            if (!strcmp(v->name, "gull_film")) test_log("life lab: gull %d state %d at (%.1f, %.1f, %.1f)", s_lab_gull, s_gull[s_lab_gull].st, s_gull[s_lab_gull].p.x, s_gull[s_lab_gull].p.y, s_gull[s_lab_gull].p.z);
        }
    } else if (mode == 1) {
        if (s_lf >= 4 && (s_lf - 4) % FILM_EVERY == 0 && (s_lf - 4) / FILM_EVERY < FILM_SHOTS) {
            char f[96];
            snprintf(f, sizeof f, "%s_%02d", n, (s_lf - 4) / FILM_EVERY);
            test_shot(f);
        }
    } else if (mode == 4) {
        // the onlookers idle, then a cheer, a gasp and applause, each caught at its peak
        char f[96];
        if (s_lf == 40 || s_lf == 80)
            test_log("life view %s%s: %d onlookers, life tris=%u draws=%u (real %d near %d far %d shadows %d), cpu %.3fms (upd %.3f draw %.3f [real %.3f fig %.3f shadow %.3f])", n,
                     s_lf == 80 ? " cheering" : "", s_nlook, (unsigned)s_tris, (unsigned)s_draws, s_nreal, s_nfa, s_nfb, s_nshadow, ms, s_ms_upd, s_ms_draw, s_ms_real, s_ms_fig, s_ms_sh);
        if (s_lf == 40) test_shot(n);
        if (s_lf == 60) world_life_react(LIFE_CHEER);
        if (s_lf == 90) { snprintf(f, sizeof f, "%s_cheer", n); test_shot(f); }
        if (s_lf == 170) world_life_react(LIFE_GASP);
        if (s_lf == 192) { snprintf(f, sizeof f, "%s_gasp", n); test_shot(f); }
        if (s_lf == 240) world_life_react(LIFE_APPLAUSE);
        if (s_lf == 270) { snprintf(f, sizeof f, "%s_applause", n); test_shot(f); }
    } else if (s_lf == 3) {
        test_shot(n);
    } else if (s_lf == 11) {
        test_log("life view %s: worst frame %.3fms", n, s_view_ms_max);
        test_log("life view %s: life tris=%u draws=%u (real %d near %d far %d dot %d shadows %d), cpu %.3fms (upd %.3f [agents %.3f] draw %.3f [real %.3f fig %.3f shadow %.3f crit %.3f]), %d out", n,
                 (unsigned)s_tris, (unsigned)s_draws, s_nreal, s_nfa, s_nfb, s_ndot, s_nshadow, ms, s_ms_upd, s_ms_agents, s_ms_draw, s_ms_real, s_ms_fig, s_ms_sh, s_ms_crit,
                 world_life_population());
    } else if (s_lf == 5) {
        s_on_t = gfx_tris_last_frame();
        s_on_d = gfx_draws_last_frame();
    } else if (s_lf == 6 && mode != 2) {
        // frame 4 had life, frame 5 did not
        u32 ot = gfx_tris_last_frame(), od = gfx_draws_last_frame();
        u32 lt = s_on_t > ot ? s_on_t - ot : 0, ld = s_on_d > od ? s_on_d - od : 0;
        if (v->detail >= 1) {
            int panes = v->detail == 1 ? 2 : 4;
            lt /= (u32)panes;
            ld /= (u32)panes;
        }
        test_log("life view %s measured: %u tris %u draws per view", n, (unsigned)lt, (unsigned)ld);
        if (lt > s_meas_t) s_meas_t = lt;
        if (ld > s_meas_d) s_meas_d = ld;
    }
    if (++s_lf > hold) lab_next();
}

const Scene scene_life_lab = {"life_lab", lab_enter, NULL, lab_draw, NULL};
