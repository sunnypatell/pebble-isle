// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// harbour water: a heightfield wave sim (wakes, splash rings, reflections off the walls),
// a foam field, and a per-vertex dusk shading pass (sky, sun, lamplight) with scrolling ripples
#include "skiff.h"
#include "../../core/mem.h"
#include "../../core/world.h"

#define NV (WG_VX * WG_VZ)
#define IDX(i, j) ((j) * WG_VX + (i))

// wave speed ~4 units/s so a skiff at full chat outruns its own waves and leaves a v wake
#define WAVE_A    0.0192f
#define WAVE_DAMP 0.988f
#define FOAM_KEEP 0.992f
#define FOAM_SPREAD 0.014f       // to each neighbour a step: enough to soften a wake, not to thin it away
#define DIP_MAX   0.34f          // the deepest a blast may press the surface: the open sea lies under it

static float s_ha[NV], s_hb[NV];
static float *s_h = s_ha, *s_hp = s_hb;
static float s_foam_a[NV], s_foam_b[NV];
static float *s_foam = s_foam_a, *s_foam_next = s_foam_b;
static u8 s_solid[NV];
static float s_sand[NV];

// what the shading needs to know about a vertex's place, a cache line each
typedef struct {
    float edge, shade;             // nearness to a wall, and contact darkening at its foot
    float sun, band;               // low sun past the walls, and the strip of ripples it rakes
    float refl;                    // stonework mirrored
    float warm, lref;              // lamplight on the water, and where each lantern mirrors toward the camera
    float inv;                     // 1 / distance to the camera
} Spot;
static Spot s_spot[NV] ATTRIBUTE_ALIGN(32);
static V3 s_eye;

typedef struct { u16 at, n; } Span;
static Span s_open[NV / 2];        // open water, row by row
static int s_nopen;
static u8 s_from[WG_VZ], s_to[WG_VZ];   // the vertices of each row that a quad uses

static Mesh* s_mesh;
static u32 s_foam_clr[NV] ATTRIBUTE_ALIGN(32);   // the foam layer: the water's own mesh in other colors
static u32 s_steps;

#define SUN_TO g_key_to

// background swell: three crossing sines, separable so the vertex loop is pure multiply-adds
#define NW 3
static const float SW[NW][4] = {{0.75f, 0.42f, 1.3f, 0.022f}, {-0.38f, 1.05f, 1.75f, 0.016f}, {1.6f, -0.9f, 2.6f, 0.008f}};

static void sky_lut(void);
static inline bool cell_of(float x, float z, int* i, int* j, float* fx, float* fz);
static void splat(float x, float z, float r, float* field, float amount, bool ring);

static inline float vx(int i) { return WG_X0 + i * WG_CELL; }
static inline float vz(int j) { return WG_Z0 + j * WG_CELL; }

// out of sight: under the masonry, or behind the quay. a pontoon has open water below it
static bool buried(int i, int j) {
    float x = vx(i), z = vz(j);
    return fabsf(x) > ARENA_HX || fabsf(z) > ARENA_HZ || arena_point_masonry(x, z);
}

void water_init(void) {
    // solid mask and distance-to-wall terms from the arena layout
    s_nopen = 0;
    for (int j = 0; j < WG_VZ; j++)
        for (int i = 0; i < WG_VX; i++) {
            bool edge_cell = i == 0 || j == 0 || i == WG_VX - 1 || j == WG_VZ - 1;
            s_solid[IDX(i, j)] = edge_cell || arena_point_solid(vx(i), vz(j), 0.05f);
            if (s_solid[IDX(i, j)]) continue;
            if (s_solid[IDX(i, j) - 1]) s_open[s_nopen++] = (Span){(u16)IDX(i, j), 0};
            s_open[s_nopen - 1].n++;
        }
    for (int j = 0; j < WG_VZ; j++)
        for (int i = 0; i < WG_VX; i++) {
            float best = 9;
            for (int dj = -3; dj <= 3; dj++)
                for (int di = -3; di <= 3; di++) {
                    int a = clampi(i + di, 0, WG_VX - 1), b = clampi(j + dj, 0, WG_VZ - 1);
                    if (s_solid[IDX(a, b)]) best = minf(best, sqrtf((float)(di * di + dj * dj)) * WG_CELL);
                }
            s_spot[IDX(i, j)].edge = s_solid[IDX(i, j)] ? 1.0f : smoothstep(0.75f, 0.1f, best);
            // contact darkening at the foot of walls and under the pontoon lips
            s_spot[IDX(i, j)].shade = 1.0f - 0.32f * smoothstep(1.4f, 0.0f, best);
            s_sand[IDX(i, j)] = arena_shallow(vx(i), vz(j));
        }
    mb_begin(0);
    for (int j = 0; j < WG_VZ; j++)
        for (int i = 0; i < WG_VX; i++) mb_vert(v3(vx(i), 0, vz(j)), v3(0, 1, 0), rgba(30, 70, 90, 230));
    memset(s_from, WG_VX, sizeof s_from);
    memset(s_to, 0, sizeof s_to);
    for (int j = 0; j < WG_NZ; j++)
        for (int i = 0; i < WG_NX; i++) {
            if (buried(i, j) && buried(i + 1, j) && buried(i, j + 1) && buried(i + 1, j + 1)) continue;
            mb_quad(IDX(i, j + 1), IDX(i + 1, j + 1), IDX(i + 1, j), IDX(i, j));
            for (int e = j; e <= j + 1; e++) {
                if (i < s_from[e]) s_from[e] = (u8)i;
                if (i >= s_to[e]) s_to[e] = (u8)(i + 1);
            }
        }
    s_mesh = mb_end(0);
    sky_lut();
    water_reset();
}

// what the fixed camera sees mirrored in each vertex (the stonework or the sky), and whether
// the low sun reaches it past the walls. both only depend on the view, so they are baked once
void water_bake_view(V3 eye_world) {
    V3 eye = v3_sub(eye_world, g_org);
    float lx = SUN_TO.x, lz = SUN_TO.z, lh = sqrtf(lx * lx + lz * lz);
    float rise = SUN_TO.y / lh;
    lx /= lh;
    lz /= lh;
    for (int j = 0; j < WG_VZ; j++)
        for (int i = 0; i < WG_VX; i++) {
            int k = IDX(i, j);
            float x = vx(i), z = vz(j);
            float sun = 1, refl = 0;
            if (!s_solid[k]) {
                for (float t = 0.15f; t < 2.6f; t += 0.15f)
                    if (arena_point_solid(x + lx * t, z + lz * t, 0) && rise * t < WALL_TOP - 0.1f) {
                        sun = 0;
                        break;
                    }
                V3 v = v3_norm(v3(x - eye.x, -eye.y, z - eye.z));
                float hl = sqrtf(v.x * v.x + v.z * v.z) + 1e-5f, up = -v.y / hl;
                for (float t = 0.1f; t < 2.6f; t += 0.12f)
                    if (up * t < WALL_TOP && arena_point_solid(x + v.x / hl * t, z + v.z / hl * t, 0)) {
                        refl = 1 - smoothstep(0.6f, 2.6f, t) * 0.5f;
                        break;
                    }
            }
            s_hp[k] = sun;
            s_spot[k].refl = refl;
        }
    // soften the shadow edge a touch
    for (int j = 0; j < WG_VZ; j++)
        for (int i = 0; i < WG_VX; i++) {
            float a = 0, n = 0;
            for (int dj = -1; dj <= 1; dj++)
                for (int di = -1; di <= 1; di++) {
                    int a_i = clampi(i + di, 0, WG_VX - 1), a_j = clampi(j + dj, 0, WG_VZ - 1);
                    a += s_hp[IDX(a_i, a_j)];
                    n += 1;
                }
            // the low sun reaches in from the west wall
            float bd = (vx(i) + 0.45f * vz(j) + 3.0f) * 0.14f;
            s_spot[IDX(i, j)].sun = a / n;
            s_spot[IDX(i, j)].band = expf(-bd * bd) * a / n;
        }
    water_reset();
    // each lantern: a soft warm pool at its foot, and a narrow streak where the surface mirrors it
    for (int k = 0; k < NV; k++) {
        float x = vx(k % WG_VX), z = vz(k / WG_VX);
        Spot* v = &s_spot[k];
        v->warm = v->lref = 0;
        for (int l = 0; l < g_arena.nlamps && !s_solid[k]; l++) {
            V3 L = g_arena.lamps[l];
            float dx = x - L.x, dz = z - L.z, ex = eye.x - L.x, ez = eye.z - L.z, el = sqrtf(ex * ex + ez * ez) + 1e-4f;
            v->warm = minf(1, v->warm + expf(-(dx * dx + dz * dz) * 0.22f));
            float along = (dx * ex + dz * ez) / el - el * L.y / (L.y + eye.y), across = (dx * ez - dz * ex) / el;
            float ka = along > 0 ? 0.16f : 0.8f;
            v->lref = maxf(v->lref, expf(-across * across * 4.5f - along * along * ka));
        }
    }
}

void water_free(void) {
    mesh_free(s_mesh);
    s_mesh = NULL;
}

void water_reset(void) {
    memset(s_ha, 0, sizeof s_ha);
    memset(s_hb, 0, sizeof s_hb);
    memset(s_foam_a, 0, sizeof s_foam_a);
    memset(s_foam_b, 0, sizeof s_foam_b);
    s_steps = 0;
}

void water_step(void) {
    // explicit wave equation; the new field overwrites the previous one in place. foam spreads a little and fades
    for (const Span* w = s_open; w < s_open + s_nopen; w++) {
        const float *h = s_h + w->at, *f = s_foam + w->at;
        float *hp = s_hp + w->at, *next = s_foam_next + w->at;
        for (int i = 0; i < w->n; i++) {
            float lap = h[i - 1] + h[i + 1] + h[i - WG_VX] + h[i + WG_VX] - 4 * h[i];
            hp[i] = clampf(h[i] + (h[i] - hp[i]) * WAVE_DAMP + WAVE_A * lap, -DIP_MAX, 0.6f);
            next[i] = (f[i] * (1 - 4 * FOAM_SPREAD) + (f[i + 1] + f[i - WG_VX] + f[i + WG_VX] + f[i - 1]) * FOAM_SPREAD) * FOAM_KEEP;
        }
    }
    float* t = s_h;
    s_h = s_hp;
    s_hp = t;
    t = s_foam;
    s_foam = s_foam_next;
    s_foam_next = t;
    // the eddy carries the foam: sample upstream, and seed thin streaks off the jetty tips and corners
    if (g_arena.current > 0) {
        // the drift along x only changes by row and the one along z only by column, both under a cell a step
        const float per = DT * 2.0f / WG_CELL;
        float dx[WG_VZ], dz[WG_VX], u;
        for (int j = 0; j < WG_VZ; j++) arena_current(0, vz(j), &dx[j], &u);
        for (int i = 0; i < WG_VX; i++) arena_current(vx(i), 0, &u, &dz[i]);
        for (const Span* w = s_open; w < s_open + s_nopen; w++) {
            float ox = dx[w->at / WG_VX] * per, fx = ox > 0 ? 1 - ox : -ox;
            const float* oz = dz + w->at % WG_VX;
            for (int i = 0; i < w->n; i++) {
                float o = oz[i] * per, fz = o > 0 ? 1 - o : -o;
                const float* f = s_foam + w->at + i - (ox > 0) - (o > 0 ? WG_VX : 0);
                s_foam_next[w->at + i] = lerpf(lerpf(f[0], f[1], fx), lerpf(f[WG_VX], f[WG_VX + 1], fx), fz);
            }
        }
        t = s_foam;
        s_foam = s_foam_next;
        s_foam_next = t;
        static const float SEED[6][2] = {{-11.5f, -6.0f}, {11.5f, 6.0f}, {-11.0f, 5.5f}, {11.0f, -5.5f}, {-4.0f, -3.5f}, {4.0f, 3.5f}};
        for (int k = 0; k < 6; k++) splat(SEED[k][0], SEED[k][1], 0.35f, s_foam, 0.06f * g_arena.current, false);
    }
    s_steps++;
}

static inline bool cell_of(float x, float z, int* i, int* j, float* fx, float* fz) {
    float gx = (x - WG_X0) / WG_CELL, gz = (z - WG_Z0) / WG_CELL;
    if (gx < 0 || gz < 0 || gx >= WG_NX || gz >= WG_NZ) return false;
    *i = (int)gx;
    *j = (int)gz;
    *fx = gx - *i;
    *fz = gz - *j;
    return true;
}

float water_height(float x, float z) {
    int i, j;
    float fx, fz;
    if (!cell_of(x, z, &i, &j, &fx, &fz)) return 0;
    int k = IDX(i, j);
    return lerpf(lerpf(s_h[k], s_h[k + 1], fx), lerpf(s_h[k + WG_VX], s_h[k + WG_VX + 1], fx), fz);
}

// the surface as drawn: the simulated waves and the background swell
float water_level(float x, float z) {
    float h = water_height(x, z), hs = 0;
    int i, j;
    float fx, fz;
    if (!cell_of(x, z, &i, &j, &fx, &fz)) return h;
    for (int w = 0; w < NW; w++) hs += SW[w][3] * sinf(SW[w][0] * x + SW[w][1] * z + SW[w][2] * g_time);
    return h + hs * (1 - s_spot[IDX(i, j)].edge * 0.6f);
}

// the highest the surface stands within r of a point: flat decals laid above it are never cut by a wave
float water_crest(float x, float z, float r) {
    float top = -1;
    for (int k = 0; k < 9; k++) {
        float a = k * TAU_F / 8, d = k == 8 ? 0 : r;
        top = maxf(top, water_level(x + cosf(a) * d, z + sinf(a) * d));
    }
    return top + 0.03f;
}

void water_gradient(float x, float z, float* gx, float* gz) {
    float e = WG_CELL;
    *gx = (water_height(x + e, z) - water_height(x - e, z)) / (2 * e);
    *gz = (water_height(x, z + e) - water_height(x, z - e)) / (2 * e);
}

static void splat(float x, float z, float r, float* field, float amount, bool ring) {
    int i0 = clampi((int)((x - r - WG_X0) / WG_CELL), 1, WG_VX - 2), i1 = clampi((int)((x + r - WG_X0) / WG_CELL) + 1, 1, WG_VX - 2);
    int j0 = clampi((int)((z - r - WG_Z0) / WG_CELL), 1, WG_VZ - 2), j1 = clampi((int)((z + r - WG_Z0) / WG_CELL) + 1, 1, WG_VZ - 2);
    for (int j = j0; j <= j1; j++)
        for (int i = i0; i <= i1; i++) {
            int k = IDX(i, j);
            if (s_solid[k]) continue;
            float dx = vx(i) - x, dz = vz(j) - z, d = sqrtf(dx * dx + dz * dz) / r;
            if (d >= 1) continue;
            float w = ring ? sinf(d * PI_F) : (1 - d * d) * (1 - d * d);
            field[k] += amount * w;
        }
}

void water_push(float x, float z, float r, float amount) { splat(x, z, r, s_h, -amount, false); }

void water_foam(float x, float z, float r, float amount) {
    splat(x, z, r, s_foam, amount, false);
}

void water_ring(float x, float z, float r, float amount) {
    splat(x, z, r * 0.45f, s_h, -amount, false);
    splat(x, z, r, s_h, amount * 0.35f, true);
    splat(x, z, r * 1.1f, s_foam, 0.9f, false);
}

u32 water_digest(void) {
    u32 d = s_steps;
    for (int k = 0; k < NV; k += 37) {
        union { float f; u32 u; } a = {s_h[k]}, b = {s_foam[k]};
        d = d * 31u + a.u + b.u * 7u;
    }
    return d;
}

// ---------------------------------------------------------------- shading

static float s_col[WG_VX][NW + 1][2], s_row[WG_VZ][NW + 1][2];   // sine and cosine of each swell along x and z
static float s_sky[33][3];
static u32 s_foam_lit[320];            // the foam's color by the light on it, 256 = full

static void sky_lut(void) {
    // reflected elevation -> the dusk sky: warm at the horizon, mauve, then deep blue overhead
    GXColor hor = world_sky_horizon(), top = world_sky_top(), mid = rgb(196, 124, 118);
    for (int k = 0; k <= 32; k++) {
        float e = k / 32.0f;
        // the play camera looks steeply down, so what it mirrors is mostly the blue hour overhead
        GXColor zen = color_lerp(top, rgb(104, 112, 156), 0.75f);
        GXColor c = e < 0.32f ? color_lerp(hor, mid, smoothstep(0.02f, 0.32f, e)) : color_lerp(mid, zen, smoothstep(0.32f, 0.95f, e));
        s_sky[k][0] = c.r;
        s_sky[k][1] = c.g;
        s_sky[k][2] = c.b;
    }
    for (int k = 0; k < ARRAY_LEN(s_foam_lit); k++) {
        float l = (k + 0.5f) / 256;
        s_foam_lit[k] = (u32)minf(250 * l, 255) << 24 | (u32)minf(232 * l, 255) << 16 | (u32)minf(216 * l, 255) << 8;
    }
}

static float s_still[WG_VX][NW + 1][2];
static bool s_tables;

static void swell_tables(float t) {
    // spatial sines are fixed; time only rotates them, so a frame costs two trig calls per wave
    if (!s_tables) {
        for (int w = 0; w <= NW; w++) {
            float kx = w < NW ? SW[w][0] : 1.7f, kz = w < NW ? SW[w][1] : 2.3f;
            for (int i = 0; i < WG_VX; i++) s_still[i][w][0] = sinf(kx * vx(i)), s_still[i][w][1] = cosf(kx * vx(i));
            for (int j = 0; j < WG_VZ; j++) s_row[j][w][0] = sinf(kz * vz(j)), s_row[j][w][1] = cosf(kz * vz(j));
        }
        s_tables = true;
    }
    for (int w = 0; w <= NW; w++) {
        float om = w < NW ? SW[w][2] : 1.4f, st = sinf(om * t), ct = cosf(om * t);
        for (int i = 0; i < WG_VX; i++) {
            const float* b = s_still[i][w];
            s_col[i][w][0] = b[0] * ct + b[1] * st;
            s_col[i][w][1] = b[1] * ct - b[0] * st;
        }
    }
}

static void update_mesh(float t) {
    V3 eye = v3_sub(gfx_current_camera()->eye, g_org);
    swell_tables(t);
    // a newton step an update keeps each vertex's distance to the camera true as it drifts; only a cut takes the roots
    if (v3_dist(eye, s_eye) > 0.05f * eye.y)
        for (int k = 0; k < NV; k++) s_spot[k].inv = 1.0f / v3_dist(eye, v3(vx(k % WG_VX), 0, vz(k / WG_VX)));
    s_eye = eye;
    const float deep[3] = {20, 72, 90}, mid[3] = {36, 112, 126};
    const float GX_ = g_glint_to.x, GZ_ = g_glint_to.z;
    const float LX = SUN_TO.x, LY = SUN_TO.y, LZ = SUN_TO.z;
    f32* pos = s_mesh->pos;
    u8* clr = s_mesh->clr;
    // half the rows each frame, alternating: every vertex refreshes at 30 hz, which the eye can't tell
    static u32 parity;
    parity ^= 1;
    for (int j = (int)parity; j < WG_VZ; j += 2) {
        float bz = 0.35f + 0.65f * saturate((vz(j) + ARENA_HZ) / (2 * ARENA_HZ));
        const float row[3] = {lerpf(deep[0], mid[0], bz), lerpf(deep[1], mid[1], bz), lerpf(deep[2], mid[2], bz)};
        const float (*rw)[2] = s_row[j];
        const float s0 = SW[0][3] * rw[0][0], c0 = SW[0][3] * rw[0][1], s1 = SW[1][3] * rw[1][0], c1 = SW[1][3] * rw[1][1];
        const float s2 = SW[2][3] * rw[2][0], c2 = SW[2][3] * rw[2][1], s3 = rw[NW][0], c3 = rw[NW][1];
        const float ez = vz(j) - eye.z;
        float ex = vx(s_from[j]) - eye.x;
        for (int i = s_from[j], k = IDX(i, j); i <= s_to[j]; i++, k++, ex += WG_CELL) {
            Spot* v = &s_spot[k];
            const float (*cl)[2] = s_col[i], *hh = s_h + k;
            float shade = v->shade, sun = v->sun, calm = 1 - v->edge * 0.6f;
            float hs = cl[0][0] * c0 + cl[0][1] * s0 + cl[1][0] * c1 + cl[1][1] * s1 + cl[2][0] * c2 + cl[2][1] * s2;
            float d0 = cl[0][1] * c0 - cl[0][0] * s0, d1 = cl[1][1] * c1 - cl[1][0] * s1, d2 = cl[2][1] * c2 - cl[2][0] * s2;
            float h = hh[0] + hs * calm;
            pos[k * 3 + 1] = h;
            // exaggerated slopes read better from the high camera
            float sx = SW[0][0] * d0 + SW[1][0] * d1 + SW[2][0] * d2, sz = SW[0][1] * d0 + SW[1][1] * d1 + SW[2][1] * d2;
            float nx = -((hh[1] - hh[-1]) * (1.3f / WG_CELL) + sx * 3.0f * calm), nz = -((hh[WG_VX] - hh[-WG_VX]) * (1.3f / WG_CELL) + sz * 3.0f * calm);
            // 1 / sqrt(1 + q): a cubic is within 2e-4 on all but the steepest splashes
            float q = nx * nx + nz * nz;
            float ny = q < 0.75f ? 0.99982f + q * (-0.491169f + q * (0.305187f - q * 0.112266f)) : 1.0f / sqrtf(1 + q);
            nx *= ny;
            nz *= ny;
            float py = h - eye.y, inv = v->inv;
            inv *= 1.5f - 0.5f * inv * inv * (ex * ex + py * py + ez * ez);
            v->inv = inv;
            float px = ex * inv, pz = ez * inv;
            py *= inv;
            float vn = px * nx + py * ny + pz * nz, nl = nx * LX + ny * LY + nz * LZ, ndl = nl - LY;
            float ry = py - 2 * vn * ny, rl = px * LX + py * LY + pz * LZ - 2 * vn * nl;
            // looking down into a harbour you see the water itself; the sky only takes over at grazing angles
            float oc = 1 - saturate(-vn), fres = minf(0.14f + 1.6f * oc * oc, 0.62f) * (0.7f + 0.3f * shade);
            const float* sky = s_sky[(int)(saturate(ry) * 32.0f)];
            float sr = sky[0], sg = sky[1], sb = sky[2];
            if (v->refl > 0) {
                // the stonework mirrored at its foot, broken up by the ripples
                float m = v->refl * maxf(1.0f - (fabsf(nx) + fabsf(nz)) * 2.5f, 0.35f);
                sr += (96 - sr) * m;
                sg += (90 - sg) * m;
                sb += (92 - sb) * m;
                fres += (0.62f - fres) * m;
            }
            float br = row[0], bg = row[1], bb = row[2], sd = s_sand[k];
            if (sd > 0) {
                // over the sandbar the bottom shows through: turquoise where it shelves, then gold sand
                float a = saturate(sd * 2.2f) * 0.8f, b = smoothstep(0.35f, 0.95f, sd) * 0.86f;
                br = lerpf(lerpf(br, 74, a), 206, b);
                bg = lerpf(lerpf(bg, 168, a), 178, b);
                bb = lerpf(lerpf(bb, 158, a), 122, b);
            }
            // wave faces turned to the low sun catch warm light; backs fall into shadow
            float lit = 0.66f + 0.34f * sun, tone = shade * lit * clampf(1.0f + 1.5f * ndl * lit, 0.7f, 1.32f);
            float sp = saturate(rl);
            sp *= sp;
            sp *= sp;
            sp *= sp;
            sp *= sp;
            sp *= sp * 1.4f * sun;
            // it lights only the ripples tilted toward it
            float sunny = v->band * saturate((nx * GX_ + nz * GZ_) * 9.0f - 0.1f), gk = sunny * 0.42f, warm = v->warm * (0.7f + 6.0f * nz);
            float r = (br + (sr - br) * fres) * tone + sp * 255 + warm * 78, g = (bg + (sg - bg) * fres) * tone + sp * 190 + warm * 46,
                  b = (bb + (sb - bb) * fres) * tone + sp * 130 + warm * 16;
            u8* c = &clr[k * 4];
            c[0] = (u8)clampf(r + (236 - r) * gk, 0, 255);
            c[1] = (u8)clampf(g + (156 - g) * gk, 0, 255);
            c[2] = (u8)clampf(b + (92 - b) * gk, 0, 255);
            c[3] = (u8)(saturate(maxf(sunny * 1.3f, v->lref * (0.9f + 5.0f * (nx + nz)))) * 255);
            // foam: the sim's field plus the wash at every wall, at half scale to match the texture
            float foam = s_foam[k];
            if (v->edge > 0 || sd > 0) {
                float wash = cl[NW][0] * c3 + cl[NW][1] * s3;
                if (!s_solid[k]) foam = maxf(foam, v->edge * (0.60f + 0.30f * wash));
                if (sd > 0) foam = maxf(foam, (1 - fabsf(sd - 0.3f) * 5.0f) * (0.62f + 0.3f * wash));
            }
            float fl = clampf(0.9f + 1.5f * ndl, 0.75f, 1.1f) * (0.74f + 0.26f * sun) + 0.12f * v->warm;
            s_foam_clr[k] = s_foam_lit[(int)(fl * 256)] | (u32)(minf(foam, 1.3f) * 127);
        }
    }
    DCFlushRange(pos, NV * 12);
    DCFlushRange(clr, NV * 4);
    DCFlushRange(s_foam_clr, sizeof s_foam_clr);
    GX_InvVtxCache();
}

static void bind_grid(const Mesh* m, const void* clr) {
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_NRM, GX_INDEX16);
    GX_SetVtxDesc(GX_VA_CLR0, GX_INDEX16);
    GX_SetArray(GX_VA_POS, m->pos, 12);
    GX_SetArray(GX_VA_NRM, m->nrm, 12);
    GX_SetArray(GX_VA_CLR0, (void*)clr, 4);
}

static void load_tex_mtx(u32 id, float scale, float rot, float sx, float sz) {
    float c = cosf(rot) / scale, s = sinf(rot) / scale;
    Mtx m = {{c, 0, s, sx}, {-s, 0, c, sz}, {0, 0, 0, 1}};
    GX_LoadTexMtxImm(m, id, GX_MTX2x4);
}

void water_draw(float t) {
    if (!s_mesh || !s_mesh->dl_size) return;
    update_mesh(t);
    Mtx model, view, mv;
    mtx_trs(model, g_org, 0, v3(1, 1, 1));
    gfx_view_mtx(view);
    guMtxConcat(view, model, mv);
    GX_LoadPosMtxImm(mv, GX_PNMTX0);
    GX_LoadNrmMtxImm(mv, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, true);
    gfx_cull(GX_CULL_NONE);

    // pass 1: body color x two drifting ripple layers, plus glints that wink as two layers cross
    bind_grid(s_mesh, s_mesh->clr);
    load_tex_mtx(GX_TEXMTX0, 3.6f, 0.12f, t * 0.021f, t * 0.017f);
    load_tex_mtx(GX_TEXMTX1, 2.3f, -0.2f, -t * 0.034f, t * 0.023f);
    load_tex_mtx(GX_TEXMTX2, 2.6f, 0.0f, t * 0.012f, -t * 0.02f);
    load_tex_mtx(GX_TEXMTX3, 1.9f, 0.4f, -t * 0.07f, t * 0.11f);
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(4);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX0);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX1);
    GX_SetTexCoordGen(GX_TEXCOORD2, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX2);
    GX_SetTexCoordGen(GX_TEXCOORD3, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX3);
    tex_bind(&g_tx_water, GX_TEXMAP0);
    tex_bind(&g_tx_glint, GX_TEXMAP1);
    tex_bind(&g_tx_foam, GX_TEXMAP2);
    GX_SetNumTevStages(5);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_RASC, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP0, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_CPREV, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    // glints: flecks x the vertex mask (alpha) x a drifting web, so each one winks
    GX_SetTevOrder(GX_TEVSTAGE2, GX_TEXCOORD2, GX_TEXMAP1, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE2, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_TEXC, GX_CC_RASA, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVREG1);
    GX_SetTevAlphaOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVREG1);
    GX_SetTevOrder(GX_TEVSTAGE3, GX_TEXCOORD3, GX_TEXMAP2, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE3, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE3, GX_CC_ZERO, GX_CC_C1, GX_CC_TEXC, GX_CC_ZERO);
    GX_SetTevAlphaIn(GX_TEVSTAGE3, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_4, GX_TRUE, GX_TEVREG1);
    GX_SetTevAlphaOp(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVREG1);
    GX_SetTevKColor(GX_KCOLOR0, rgba(255, 198, 132, 240));
    GX_SetTevKColorSel(GX_TEVSTAGE4, GX_TEV_KCSEL_K0);
    GX_SetTevKAlphaSel(GX_TEVSTAGE4, GX_TEV_KASEL_K0_A);
    GX_SetTevOrder(GX_TEVSTAGE4, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
    GX_SetTevSwapMode(GX_TEVSTAGE4, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE4, GX_CC_ZERO, GX_CC_C1, GX_CC_KONST, GX_CC_CPREV);
    GX_SetTevAlphaIn(GX_TEVSTAGE4, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
    GX_SetTevColorOp(GX_TEVSTAGE4, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE4, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_CallDispList(s_mesh->dl, s_mesh->dl_size);
    gfx_count(s_mesh->ntris, 1);

    // pass 2: foam on the same mesh, so no wave can cut it. alpha = (web + amount - 1) x 2 x amount
    gfx_depth(true, false);
    mtx_trs(model, v3_add(g_org, v3(0, 0.012f, 0)), 0, v3(1, 1, 1));
    guMtxConcat(view, model, mv);
    GX_LoadPosMtxImm(mv, GX_PNMTX0);
    bind_grid(s_mesh, s_foam_clr);
    load_tex_mtx(GX_TEXMTX0, 2.0f, 0.5f, t * 0.012f, -t * 0.008f);
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX0);
    tex_bind(&g_tx_foam, GX_TEXMAP0);
    GX_SetNumTevStages(2);
    GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV);
    GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_APREV, GX_CA_RASA, GX_CA_ZERO);
    GX_SetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_TEXA, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_SUBHALF, GX_CS_SCALE_4, GX_TRUE, GX_TEVPREV);
    GX_CallDispList(s_mesh->dl, s_mesh->dl_size);
    gfx_count(s_mesh->ntris, 1);
    gfx_cull(GX_CULL_BACK);
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}
