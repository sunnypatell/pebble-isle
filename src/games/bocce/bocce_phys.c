// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// beach bocce physics: the court's sand (slope, undulations, wet band, trodden path) and the
// balls on it. fixed substeps, sphere-sphere impulses, a driftwood backstop. deterministic
#include "bocce.h"

#include "../../core/mem.h"

Phys g_ph;
static Phys s_pred;
static bool s_flat;
static int s_pred_frames;

// the sand is analytic, baked once into a grid: the physics reads it thousands of times a frame. a
// spot's height and drag are always wanted together, so they lie together
#define GSTEP 0.05f
#define GNX ((int)((FIELD_X1 - FIELD_X0) / GSTEP + 0.5f) + 1)
#define GNZ ((int)((FIELD_Z1 - FIELD_Z0) / GSTEP + 0.5f) + 1)
typedef struct { float h, drag; } Sand;
static Sand* s_sand;
static float* s_wet;

// ---------------------------------------------------------------- the sand

static float bump(float x, float z, float cx, float cz, float rx, float rz) {
    float dx = (x - cx) / rx, dz = (z - cz) / rz;
    return expf(-(dx * dx + dz * dz));
}

// distance outside the simulated field's inner rim (negative inside)
static float rim_in(float x, float z) {
    float dx = minf(x - FIELD_X0, FIELD_X1 - x), dz = minf(z - FIELD_Z0, FIELD_Z1 - z);
    return minf(dx, dz);
}

static float wet_exact(float x, float z) {
    return smoothstep(0.85f, 1.4f, -x + 0.12f * sinf(z * 0.9f + 0.6f) + 0.05f * sinf(z * 2.7f));
}

float court_path(float x, float z) {
    if (s_flat) return 0;
    // a line of bare feet from the palapas down to the water, crossing the court on a diagonal
    float ax = -3.4f, az = 2.6f, bx = 3.4f, bz = 6.4f;
    float abx = bx - ax, abz = bz - az, t = ((x - ax) * abx + (z - az) * abz) / (abx * abx + abz * abz);
    float px = ax + abx * t, pz = az + abz * t + 0.25f * sinf(t * 5.0f);
    float d = sqrtf((x - px) * (x - px) + (z - pz) * (z - pz));
    return 1 - smoothstep(0.32f, 0.62f, d);
}

static float h_exact(float x, float z) {
    float rim = smoothstep(0.0f, 0.85f, rim_in(x, z));
    // the beach falls gently toward the sea (-x)
    float h = 0.011f * x;
    h += -0.017f * bump(x, z, -0.35f, 8.9f, 1.2f, 2.1f);
    h += 0.013f * bump(x, z, 0.95f, 5.4f, 0.9f, 1.1f);
    h += 0.010f * bump(x, z, -0.75f, 11.7f, 0.8f, 0.7f);
    h += -0.008f * bump(x, z, 1.1f, 12.6f, 0.7f, 1.0f);
    h += 0.0035f * sinf(z * 2.3f - x * 1.1f) * sinf(z * 0.7f + x * 0.4f + 1.0f);
    h -= 0.014f * wet_exact(x, z);
    // the path is packed a little lower than the loose sand either side
    h -= 0.005f * court_path(x, z);
    return lerpf(-0.062f, h, rim);
}

static float drag_exact(float x, float z) {
    float w = wet_exact(x, z), p = court_path(x, z);
    return lerpf(lerpf(2.0f, 1.45f, p), 1.05f, w);
}

void court_build(void) {
    int n = GNX * GNZ;
    s_sand = pi_alloc(sizeof(Sand) * n, 32, "bocce sand");
    s_wet = pi_alloc(sizeof(float) * n, 32, "bocce sand wet");
    for (int j = 0; j < GNZ; j++)
        for (int i = 0; i < GNX; i++) {
            float x = FIELD_X0 + i * GSTEP, z = FIELD_Z0 + j * GSTEP;
            s_sand[j * GNX + i] = (Sand){h_exact(x, z), drag_exact(x, z)};
            s_wet[j * GNX + i] = wet_exact(x, z);
        }
}

void court_free(void) {
    pi_free(s_sand);
    pi_free(s_wet);
    s_sand = NULL;
    s_wet = NULL;
}

static int cell(float x, float z, float* fx, float* fz) {
    float gx = clampf((x - FIELD_X0) / GSTEP, 0, GNX - 1.001f), gz = clampf((z - FIELD_Z0) / GSTEP, 0, GNZ - 1.001f);
    int i = (int)gx, j = (int)gz;
    *fx = gx - i;
    *fz = gz - j;
    return j * GNX + i;
}

float court_wet(float x, float z) {
    if (s_flat) return 0;
    float fx, fz;
    const float *g = &s_wet[cell(x, z, &fx, &fz)], *n = g + GNX;
    return lerpf(lerpf(g[0], g[1], fx), lerpf(n[0], n[1], fx), fz);
}

float court_h(float x, float z) {
    if (s_flat) return 0;
    float fx, fz;
    const Sand *g = &s_sand[cell(x, z, &fx, &fz)], *n = g + GNX;
    return lerpf(lerpf(g[0].h, g[1].h, fx), lerpf(n[0].h, n[1].h, fx), fz);
}

float court_feel(float x, float z, float* gx, float* gz) {
    if (s_flat) {
        *gx = *gz = 0;
        return 2.0f;
    }
    float fx, fz;
    const Sand *g = &s_sand[cell(x, z, &fx, &fz)], *n = g + GNX;
    *gx = ((g[1].h - g[0].h) * (1 - fz) + (n[1].h - n[0].h) * fz) / GSTEP;
    *gz = ((n[0].h - g[0].h) * (1 - fx) + (n[1].h - g[1].h) * fx) / GSTEP;
    return lerpf(lerpf(g[0].drag, g[1].drag, fx), lerpf(n[0].drag, n[1].drag, fx), fz);
}

int court_surface(float x, float z) {
    if (court_wet(x, z) > 0.5f) return SF_WET;
    if (court_path(x, z) > 0.5f) return SF_PATH;
    return SF_DRY;
}

bool court_inside(float x, float z, float r) {
    return fabsf(x) <= COURT_HW && z >= SHORT_Z && z + r <= LOG_Z;
}

void log_shape(float hx, float r, float bow, float seed, float dx, float* off, float* girth) {
    float t = dx / (2 * hx) + 0.5f;
    *off = bow * sinf(t * PI_F * 1.3f + 0.4f + seed);
    float ends = smoothstep(0.0f, 0.04f, t) * smoothstep(1.0f, 0.96f, t);
    *girth = r * (0.82f + 0.22f * sinf(t * PI_F) + 0.06f * sinf(t * 23.0f + seed * 3)) * lerpf(0.55f, 1.0f, ends);
}

// ---------------------------------------------------------------- bodies

static void rot_ident(float* a) {
    memset(a, 0, 9 * sizeof(float));
    a[0] = a[4] = a[8] = 1;
}

// R' = rot(axis, ang) * R, then re-orthonormalised so long rolls never shear the ball
static void rot_apply(float* R, V3 k, float ang) {
    float c = cosf(ang), s = sinf(ang), t = 1 - c;
    float Q[9] = {t * k.x * k.x + c, t * k.x * k.y - s * k.z, t * k.x * k.z + s * k.y,
                  t * k.x * k.y + s * k.z, t * k.y * k.y + c, t * k.y * k.z - s * k.x,
                  t * k.x * k.z - s * k.y, t * k.y * k.z + s * k.x, t * k.z * k.z + c};
    float o[9];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) o[i * 3 + j] = Q[i * 3] * R[j] + Q[i * 3 + 1] * R[3 + j] + Q[i * 3 + 2] * R[6 + j];
    // columns are the body axes in world space
    V3 a = v3_norm(v3(o[0], o[3], o[6])), b = v3(o[1], o[4], o[7]);
    b = v3_norm(v3_sub(b, v3_scale(a, v3_dot(a, b))));
    V3 cc = v3_cross(a, b);
    R[0] = a.x, R[3] = a.y, R[6] = a.z;
    R[1] = b.x, R[4] = b.y, R[7] = b.z;
    R[2] = cc.x, R[5] = cc.y, R[8] = cc.z;
}

void ball_rot(const Ball* b, Mtx out) {
    // the settle: a small rock back into its own dimple, purely visual
    float off = 0;
    if (b->state == BS_REST && b->rock_t < 1.6f) off = -0.007f * sinf(b->rock_t * 10.5f) * expf(-b->rock_t * 3.2f);
    float R[9];
    memcpy(R, b->ax, sizeof R);
    if (off != 0) rot_apply(R, v3_norm(v3(b->rock_dz, 0, -b->rock_dx)), off / b->r);
    for (int i = 0; i < 3; i++) {
        out[i][0] = R[i * 3] * b->r;
        out[i][1] = R[i * 3 + 1] * b->r;
        out[i][2] = R[i * 3 + 2] * b->r;
    }
    out[0][3] = b->p.x + b->rock_dx * off;
    out[1][3] = b->p.y;
    out[2][3] = b->p.z + b->rock_dz * off;
}

static void push_ev(Phys* P, int kind, int a, int b, V3 at, float speed) {
    if (!P->fx || P->nev >= MAX_EV) return;
    Event* e = &P->ev[P->nev++];
    e->kind = (u8)kind;
    e->a = (s8)a;
    e->b = (s8)b;
    e->at = at;
    e->speed = speed;
}

static void add_groove(Phys* P, const Ball* b, float yaw, float len, float depth) {
    Groove* g = &P->groove[P->groove_head];
    P->groove_head = (P->groove_head + 1) % MAX_GROOVE;
    if (P->ngroove < MAX_GROOVE) P->ngroove++;
    g->p = v3(b->p.x, court_h(b->p.x, b->p.z), b->p.z);
    g->yaw = yaw;
    g->len = len;
    g->depth = depth * (b->owner < 0 ? 0.55f : 1.0f);
    g->age = 0;
    g->owner = (u8)(b->owner < 0 ? 4 : b->owner);
}

static void add_mark(Phys* P, V3 at, float r) {
    if (!P->fx) return;
    Mark* m = &P->mark[P->mark_head];
    P->mark_head = (P->mark_head + 1) % MAX_MARKS;
    m->p = at;
    m->r = r;
    m->age = 0;
}

void phys_reset(void) {
    memset(&g_ph, 0, sizeof g_ph);
    g_ph.fx = true;
    g_ph.nball = 0;
    g_ph.watch_a = g_ph.watch_b = -1;
    Log* l = &g_ph.log[0];
    l->on = true;
    l->x = 0;
    l->z = LOG_Z;
    l->r = LOG_R;
    l->hx = LOG_HX;
    l->bow = LOG_BOW;
    l->seed = LOG_SEED;
    l->y = court_h(0, LOG_Z) + LOG_R * 0.72f;
}

void phys_set_obstacle(bool on, float x, float z) {
    Log* l = &g_ph.log[1];
    l->on = on;
    l->x = x;
    l->z = z;
    l->r = OBST_R;
    l->hx = OBST_HX;
    l->bow = OBST_BOW;
    l->seed = OBST_SEED;
    // half sunk in the sand
    l->y = court_h(x, z) + OBST_R * 0.45f;
}

static int spawn_on(Phys* P, int owner, V3 p, V3 v, float spin) {
    int i = -1;
    if (owner < 0) i = 0;
    else
        for (int k = 1; k < MAX_BALLS; k++)
            if (!P->ball[k].live && P->ball[k].state == BS_OFF) {
                i = k;
                break;
            }
    if (i < 0) return -1;
    Ball* b = &P->ball[i];
    memset(b, 0, sizeof *b);
    b->live = true;
    b->owner = (s8)owner;
    b->r = owner < 0 ? JACK_R : BALL_R;
    b->m = owner < 0 ? JACK_M : BALL_M;
    b->p = p;
    b->v = v;
    b->spin = spin;
    b->state = BS_FLY;
    rot_ident(b->ax);
    // every ball leaves the hand at a different turn of its pattern
    rot_apply(b->ax, v3(0, 1, 0), p.x * 7.0f + v.z * 3.0f + (float)i);
    if (P->nball < i + 1) P->nball = i + 1;
    P->touched = ~0u;
    P->room = 0;
    return i;
}

int phys_spawn(int owner, V3 p, V3 v, float spin) { return spawn_on(&g_ph, owner, p, v, spin); }

int phys_place(int owner, float x, float z) {
    float r = owner < 0 ? JACK_R : BALL_R;
    int i = spawn_on(&g_ph, owner, v3(x, court_h(x, z) + r - SINK, z), v3(0, 0, 0), 0);
    if (i < 0) return -1;
    Ball* b = &g_ph.ball[i];
    b->state = BS_REST;
    b->rock_t = 9;
    b->start = b->p;
    return i;
}

void phys_mark(void) {
    for (int i = 0; i < g_ph.nball; i++) {
        g_ph.ball[i].start = g_ph.ball[i].p;
        g_ph.ball[i].touched = 0;
    }
    g_ph.touched = ~0u;
    g_ph.room = 0;
}

float ball_dist(const Phys* P, int i) {
    const Ball *b = &P->ball[i], *j = &P->ball[0];
    return maxf(0, v3_dist_xz(b->p, j->p) - b->r - j->r);
}

// ---------------------------------------------------------------- stepping

static float ground_y(const Ball* b) { return court_h(b->p.x, b->p.z) + b->r - SINK; }

static void land(Phys* P, Ball* b, int idx) {
    float gx, gz;
    court_feel(b->p.x, b->p.z, &gx, &gz);
    V3 n = v3_norm(v3(-gx, 1, -gz));
    float vn = v3_dot(b->v, n);
    b->p.y = ground_y(b);
    if (vn >= 0) return;
    V3 vt = v3_sub(b->v, v3_scale(n, vn));
    float impact = -vn, ts = v3_len(vt);
    float wet = court_wet(b->p.x, b->p.z);
    float e = lerpf(0.2f, 0.12f, wet);
    // steep arrivals bury themselves: a lob lands and dies, a low roll skids on
    float steep = impact / sqrtf(impact * impact + ts * ts + 1e-6f);
    float keep = 1 - lerpf(0.85f, 0.62f, wet) * steep * steep;
    float fric = 0.16f * (1 + e) * impact;
    float nts = maxf(0, ts * keep - fric);
    vt = ts > 1e-5f ? v3_scale(vt, nts / ts) : v3(0, 0, 0);
    float up = impact > 0.9f ? e * impact : 0;
    b->v = v3_add(vt, v3_scale(n, up));
    push_ev(P, EV_LAND, idx, -1, b->p, impact);
    if (impact > 1.2f) add_mark(P, v3(b->p.x, court_h(b->p.x, b->p.z), b->p.z), b->r * (1.15f + 0.07f * impact));
    if (up < 0.35f) {
        b->state = BS_ROLL;
        b->v.y = 0;
    }
}

static void come_to_rest(Phys* P, Ball* b, int idx) {
    b->state = BS_REST;
    float s = sqrtf(b->v.x * b->v.x + b->v.z * b->v.z);
    if (s > 1e-5f) {
        b->rock_dx = b->v.x / s;
        b->rock_dz = b->v.z / s;
    }
    b->v = v3(0, 0, 0);
    b->spin = 0;
    b->rock_t = 0;
    b->p.y = ground_y(b);
    if (!court_inside(b->p.x, b->p.z, b->r)) {
        if (!b->out) push_ev(P, EV_OUT, idx, -1, b->p, 0);
        b->out = true;
    }
    push_ev(P, EV_REST, idx, -1, b->p, 0);
}

#define SPIN_KEEP 0.999062955f    // expf(-0.45 dt): what a substep leaves of the curl

static void integrate(Phys* P, Ball* b, int idx) {
    const float dt = DT / SUB;
    if (b->state == BS_FLY) {
        b->v.y -= GRAV * dt;
        b->p = v3_add(b->p, v3_scale(b->v, dt));
        if (b->p.y <= ground_y(b)) land(P, b, idx);
        return;
    }
    if (b->state != BS_ROLL) return;
    float gx, gz, rough = court_feel(b->p.x, b->p.z, &gx, &gz);
    float ax = -(5.0f / 7.0f) * GRAV * gx, az = -(5.0f / 7.0f) * GRAV * gz;
    float vx = b->v.x, vz = b->v.z, s = sqrtf(vx * vx + vz * vz);
    if (s > 1e-4f) {
        float dx = vx / s, dz = vz / s;
        // deeper sinkage at a crawl lets the ball creep its last half-roll instead of stopping dead
        float shape = lerpf(0.42f, 1.0f, smoothstep(0.02f, 0.3f, s)) * (0.85f + 0.1f * s);
        float drag = rough * shape * dt;
        // curl bites harder as the ball slows, like a hook
        float c = b->spin * 0.9f / (s + 0.7f);
        ax += -dz * c;
        az += dx * c;
        if (drag >= s) {
            vx = vz = 0;
        } else {
            vx -= dx * drag;
            vz -= dz * drag;
        }
    }
    vx += ax * dt;
    vz += az * dt;
    b->spin *= SPIN_KEEP;
    float ns = sqrtf(vx * vx + vz * vz);
    // sand holds a ball still on any slope gentler than its rolling resistance
    if (ns < 0.006f && sqrtf(ax * ax + az * az) < 0.9f * rough) {
        // b->v still holds the last motion, which sets the direction of the settle
        come_to_rest(P, b, idx);
        return;
    }
    b->v.x = vx;
    b->v.z = vz;
    b->v.y = 0;
    b->p.x += vx * dt;
    b->p.z += vz * dt;
    b->p.y = ground_y(b);
    if (!P->fx) return;
    b->groove_acc += ns * dt;
    // short strokes where the ball crawls or turns, longer ones on the run
    if (b->groove_acc >= (ns > 1.2f ? 0.15f : 0.075f)) {
        add_groove(P, b, atan2f(vx, vz), b->groove_acc, saturate(0.45f + 0.5f * (1 - smoothstep(0.2f, 3.0f, ns))));
        b->groove_acc = 0;
    }
}

static void walls(Phys* P, Ball* b, int idx) {
    float x0 = FIELD_X0 + 0.35f + b->r, x1 = FIELD_X1 - 0.35f - b->r;
    float z0 = FIELD_Z0 + 0.35f + b->r, z1 = FIELD_Z1 - 0.35f - b->r;
    if (b->p.x < x0 && b->v.x < 0) b->v.x *= -0.25f;
    if (b->p.x > x1 && b->v.x > 0) b->v.x *= -0.25f;
    if (b->p.z < z0 && b->v.z < 0) b->v.z *= -0.25f;
    if (b->p.z > z1 && b->v.z > 0) b->v.z *= -0.25f;
    b->p.x = clampf(b->p.x, x0 - 0.01f, x1 + 0.01f);
    b->p.z = clampf(b->p.z, z0 - 0.01f, z1 + 0.01f);
    // driftwood: horizontal cylinders across the court (the backstop, a ladder obstacle)
    for (int k = 0; k < MAX_LOGS; k++) {
        const Log* L = &P->log[k];
        if (!L->on || fabsf(b->p.x - L->x) >= L->hx) continue;
        float dy = b->p.y - L->y, dz = b->p.z - L->z;
        if (fabsf(dz) > b->r + L->r * 1.1f + L->bow) continue;
        float off, girth;
        log_shape(L->hx, L->r, L->bow, L->seed, b->p.x - L->x, &off, &girth);
        dz -= off;
        float d = sqrtf(dy * dy + dz * dz), rr = b->r + girth;
        if (d >= rr || d < 1e-5f) continue;
        float ny = dy / d, nz = dz / d;
        // resting on the sand the contact is horizontal; only flying balls glance off the top
        if (b->state != BS_FLY) ny = 0, nz = signf(dz);
        float vn = b->v.y * ny + b->v.z * nz;
        b->p.z += nz * (rr - d);
        if (b->state == BS_FLY) b->p.y += ny * (rr - d);
        if (vn < 0) {
            b->v.z -= 1.35f * vn * nz;
            if (b->state == BS_FLY) b->v.y -= 1.35f * vn * ny;
            b->v.x *= 0.8f;
            push_ev(P, EV_LOG, idx, -1, b->p, -vn);
            if (b->state == BS_REST) b->state = BS_ROLL;
        }
        // a ball dropped on the crown of a log never balances there: it tips off its own side
        if (b->state == BS_FLY && ny > 0.3f) b->v.z += signf(dz) * 0.6f * (DT / SUB) * 60.0f;
    }
}

// true if the two met. *near2 keeps the closest any pair came without touching
static bool collide(Phys* P, int i, int j, float* near2) {
    Ball *a = &P->ball[i], *b = &P->ball[j];
    V3 d = v3_sub(b->p, a->p);
    float rr = a->r + b->r, d2 = v3_dot(d, d);
    if (d2 >= rr * rr || d2 < 1e-12f) {
        *near2 = minf(*near2, d2);
        return false;
    }
    float dist = sqrtf(d2);
    if (a->state == BS_REST && b->state == BS_REST) {
        // two resting balls never share space: ease them apart on the sand without waking them
        float h = sqrtf(d.x * d.x + d.z * d.z), pen = rr - dist;
        if (h < 1e-6f || pen < 2e-4f) return false;
        float ia = 1.0f / a->m, ib = 1.0f / b->m, k = pen / (ia + ib) / h;
        a->p.x -= d.x * k * ia, a->p.z -= d.z * k * ia;
        b->p.x += d.x * k * ib, b->p.z += d.z * k * ib;
        a->p.y = court_h(a->p.x, a->p.z) + a->r - SINK;
        b->p.y = court_h(b->p.x, b->p.z) + b->r - SINK;
        return true;
    }
    bool ga = a->state != BS_FLY, gb = b->state != BS_FLY;
    V3 n;
    if (ga && gb) {
        float h = sqrtf(d.x * d.x + d.z * d.z);
        n = h > 1e-6f ? v3(d.x / h, 0, d.z / h) : v3(1, 0, 0);
    } else {
        n = v3_scale(d, 1.0f / dist);
        // a ball dropping square onto another never balances there: tip it off its own way
        if (fabsf(n.y) > 0.85f) {
            Ball* top = n.y > 0 ? b : a;
            float hs = sqrtf(top->v.x * top->v.x + top->v.z * top->v.z);
            V3 side = hs > 0.05f ? v3(top->v.x / hs, 0, top->v.z / hs) : v3(0.6f, 0, 0.8f);
            n = v3_norm(v3_add(n, v3_scale(side, n.y > 0 ? 0.45f : -0.45f)));
        }
    }
    float ia = 1.0f / a->m, ib = 1.0f / b->m;
    // separate along the normal by inverse mass (grounded balls stay on the sand)
    float pen = rr - dist;
    V3 sep = v3_scale(n, pen / (ia + ib));
    a->p = v3_sub(a->p, v3_scale(sep, ia));
    b->p = v3_add(b->p, v3_scale(sep, ib));
    if (ga) a->p.y = ground_y(a);
    if (gb) b->p.y = ground_y(b);
    float vrel = v3_dot(v3_sub(b->v, a->v), n);
    if (vrel >= 0) return true;
    const float e = 0.82f;
    float J = -(1 + e) * vrel / (ia + ib);
    a->v = v3_sub(a->v, v3_scale(n, J * ia));
    b->v = v3_add(b->v, v3_scale(n, J * ib));
    Ball* both[2] = {a, b};
    for (int k = 0; k < 2; k++) {
        Ball* q = both[k];
        if (q->state == BS_FLY) continue;
        if (q->v.y > 0.7f) {
            q->state = BS_FLY;
        } else {
            q->v.y = 0;
            q->state = BS_ROLL;
        }
    }
    a->hits++;
    b->hits++;
    a->touched |= 1u << j;
    b->touched |= 1u << i;
    push_ev(P, EV_CLACK, i, j, v3_lerp(a->p, b->p, a->r / rr), -vrel);
    return true;
}

// every pair with a ball of `look` in it, always in the same order: balls that met are looked at too
static bool contacts(Phys* P, u32 live, u32* look, float* near2) {
    bool met = false;
    for (u32 is = live; is; is &= is - 1) {
        int i = __builtin_ctz(is);
        u32 above = live & (~1u << i), js;
        while ((js = above & (*look >> i & 1 ? ~0u : *look))) {
            int j = __builtin_ctz(js);
            above &= ~1u << j;
            if (!collide(P, i, j, near2)) continue;
            *look |= 1u << i | 1u << j;
            met = true;
        }
    }
    return met;
}

static void watch(Phys* P) {
    const Ball *a = &P->ball[P->watch_a], *b = &P->ball[P->watch_b];
    if (!a->live || !b->live) return;
    float dx = b->p.x - a->p.x, dz = b->p.z - a->p.z, d2 = dx * dx + dz * dz;
    if (d2 > P->watch_d * P->watch_d * 1.0001f) return;
    float d = sqrtf(d2);
    if (d >= P->watch_d) return;
    P->watch_d = d;
    // which side of the mover the target lay on: + means it passed with the target to its left (+x)
    float s = sqrtf(a->v.x * a->v.x + a->v.z * a->v.z);
    if (s > 0.05f) P->watch_side = (a->v.z * dx - a->v.x * dz) / s;
}

// turns a ball by the way it went. one in the air still turns the way it left the hand, only slower
static void turn_ball(Ball* b, V3 from) {
    float dx = b->p.x - from.x, dz = b->p.z - from.z, d = sqrtf(dx * dx + dz * dz);
    if (d > 1e-5f) rot_apply(b->ax, v3(dz / d, 0, -dx / d), d / b->r * (b->state == BS_FLY ? 0.6f : 1.0f));
}

static void step_n(Phys* P, int nsub) {
    V3 from[MAX_BALLS];
    u32 live = 0;
    for (int i = 0; i < P->nball; i++) {
        if (P->ball[i].live) live |= 1u << i;
        from[i] = P->ball[i].p;
    }
    for (int s = 0; s < nsub; s++) {
        if (P->watch_a >= 0) watch(P);
        // a ball at rest is only looked at again after something touched it
        u32 look = 0;
        for (u32 is = live; is; is &= is - 1) {
            int i = __builtin_ctz(is);
            Ball* b = &P->ball[i];
            if (b->state == BS_REST && !(P->touched >> i & 1)) continue;
            V3 was = b->p;
            integrate(P, b, i);
            walls(P, b, i);
            look |= 1u << i;
            P->room -= fabsf(b->p.x - was.x) + fabsf(b->p.y - was.y) + fabsf(b->p.z - was.z);
        }
        if (!look) break;
        P->touched = 0;
        // no pair can meet before the closest one has closed the gap it had
        if (P->room > 0) continue;
        float near2 = 1e6f;
        if (contacts(P, live, &look, &near2)) {
            P->touched = look;
            contacts(P, live, &look, &near2);
            P->touched = look;
        } else {
            P->room = sqrtf(near2) - 2 * BALL_R - 0.001f;
        }
    }
    for (u32 is = live; is; is &= is - 1) {
        int i = __builtin_ctz(is);
        Ball* b = &P->ball[i];
        if (b->state == BS_REST) b->rock_t += DT * nsub / SUB;
        if (P->fx) turn_ball(b, from[i]);
    }
}

static void step_on(Phys* P) { step_n(P, SUB); }

void phys_step(void) {
    g_ph.nev = 0;
    step_on(&g_ph);
}

void phys_step_sub(int substeps) {
    g_ph.nev = 0;
    if (substeps > 0) step_n(&g_ph, substeps);
}

static bool settled_on(const Phys* P) {
    for (int i = 0; i < P->nball; i++)
        if (P->ball[i].live && (P->ball[i].state == BS_FLY || P->ball[i].state == BS_ROLL)) return false;
    return true;
}

bool phys_settled(void) { return settled_on(&g_ph); }

// ---------------------------------------------------------------- shots

typedef struct { float angle, height, fwd, side; } ShotDef;
static const ShotDef SHOT[SHOT_COUNT] = {
    {0.075f, 0.16f, 0.46f, 0.13f},    // roll: bent low, released skimming the sand
    {0.82f, 0.62f, 0.40f, 0.15f},     // lob: a high arc that lands and dies
    {0.06f, 0.30f, 0.48f, 0.13f},     // drive: hard and flat, skids, then runs at the target
};

V3 shot_release(int type, V3 thrower, float yaw) {
    const ShotDef* d = &SHOT[type];
    float s = sinf(yaw), c = cosf(yaw);
    // the right hand: ahead of the body and a little to its right (-x when facing +z)
    return v3(thrower.x + s * d->fwd - c * d->side, d->height, thrower.z + c * d->fwd + s * d->side);
}

V3 shot_velocity(int type, float yaw, float speed) {
    float a = SHOT[type].angle;
    return v3(sinf(yaw) * cosf(a) * speed, sinf(a) * speed, cosf(yaw) * cosf(a) * speed);
}

V3 shot_first_bounce(V3 from, V3 vel) {
    // y(t) = from.y + vy t - g t^2 / 2 = BALL_R
    float a = 0.5f * GRAV, b = -vel.y, c = BALL_R - from.y;
    float disc = b * b - 4 * a * c, t = (-b + sqrtf(maxf(disc, 0))) / (2 * a);
    return v3(from.x + vel.x * t, 0, from.z + vel.z * t);
}

#define NCAL 40
static float s_cal_v[SHOT_COUNT][NCAL], s_cal_d[SHOT_COUNT][NCAL];

void shot_calibrate(void) {
    s_flat = true;
    for (int t = 0; t < SHOT_COUNT; t++) {
        float best = 0;
        for (int k = 0; k < NCAL; k++) {
            float v = 0.4f + k * (13.0f - 0.4f) / (NCAL - 1);
            memset(&s_pred, 0, sizeof s_pred);
            s_pred.watch_a = s_pred.watch_b = -1;
            V3 from = shot_release(t, v3(0, 0, 0), 0);
            int i = spawn_on(&s_pred, 0, from, shot_velocity(t, 0, v), 0);
            for (int f = 0; f < 60 * 12 && !settled_on(&s_pred); f++) step_on(&s_pred);
            float d = s_pred.ball[i].p.z - from.z;
            // keep the table monotonic so the inverse is well defined
            best = maxf(best + 1e-3f, d);
            s_cal_v[t][k] = v;
            s_cal_d[t][k] = best;
        }
    }
    s_flat = false;
}

float shot_max_dist(int type) { return s_cal_d[type][NCAL - 1]; }

float shot_speed_for(int type, float dist) {
    const float* D = s_cal_d[type];
    const float* V = s_cal_v[type];
    if (dist <= D[0]) return V[0] * sqrtf(maxf(dist, 0) / maxf(D[0], 1e-3f));
    for (int k = 1; k < NCAL; k++)
        if (dist <= D[k]) return lerpf(V[k - 1], V[k], (dist - D[k - 1]) / (D[k] - D[k - 1]));
    return V[NCAL - 1];
}

// ---------------------------------------------------------------- predictions

static int s_pred_ball;

void pred_begin(int owner, V3 from, V3 vel, float spin, int watch_ball) {
    // only the bodies and the logs: grooves and marks never change how a ball runs
    s_pred.nball = g_ph.nball;
    memcpy(s_pred.ball, g_ph.ball, sizeof g_ph.ball);
    memcpy(s_pred.log, g_ph.log, sizeof g_ph.log);
    s_pred.fx = false;
    s_pred.nev = 0;
    for (int i = 0; i < s_pred.nball; i++) s_pred.ball[i].touched = 0, s_pred.ball[i].start = s_pred.ball[i].p;
    s_pred_ball = spawn_on(&s_pred, owner, from, vel, spin);
    s_pred_frames = 0;
    s_pred.watch_a = s_pred.watch_b = -1;
    s_pred.watch_d = 99;
    s_pred.watch_side = 0;
    if (watch_ball >= 0 && s_pred_ball >= 0 && watch_ball != s_pred_ball) {
        s_pred.watch_a = s_pred_ball;
        s_pred.watch_b = watch_ball;
    }
}

int g_phys_forced, g_phys_forced_state;

// anything still moving after this long is laid to rest where it is: no table runs forever
static void force_settle(Phys* P) {
    for (int i = 0; i < P->nball; i++) {
        Ball* b = &P->ball[i];
        if (!b->live || (b->state != BS_FLY && b->state != BS_ROLL)) continue;
        g_phys_forced++;
        g_phys_forced_state = b->state | (int)(b->p.z * 100) << 4;
        come_to_rest(P, b, i);
    }
}

bool pred_run(int frames) {
    for (int f = 0; f < frames; f++) {
        if (settled_on(&s_pred)) return true;
        step_on(&s_pred);
        if (++s_pred_frames > 60 * 14) force_settle(&s_pred);
    }
    return settled_on(&s_pred);
}

void phys_force_settle(void) { force_settle(&g_ph); }

V3 pred_result(int* out_flags) {
    if (s_pred_ball < 0) return v3(0, 0, 0);
    const Ball* b = &s_pred.ball[s_pred_ball];
    if (out_flags) *out_flags = (b->out ? 1 : 0) | (b->hits ? 2 : 0);
    return b->p;
}

const Phys* pred_state(void) { return &s_pred; }
int pred_ball(void) { return s_pred_ball; }
