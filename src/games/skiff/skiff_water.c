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
static float s_foam[NV], s_tmp[NV];
static u8 s_solid[NV];
static float s_edge[NV], s_shade[NV], s_sun[NV], s_refl[NV], s_sand[NV];
static float s_warm[NV], s_lref[NV];   // lamplight on the water, and where each lantern mirrors toward the camera
static Mesh* s_mesh;
static u8 s_foam_clr[NV * 4] ATTRIBUTE_ALIGN(32);   // the foam layer: the water's own mesh in other colors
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

void water_init(void) {
    // solid mask and distance-to-wall terms from the arena layout
    for (int j = 0; j < WG_VZ; j++)
        for (int i = 0; i < WG_VX; i++) {
            float x = vx(i), z = vz(j);
            bool edge_cell = i == 0 || j == 0 || i == WG_VX - 1 || j == WG_VZ - 1;
            s_solid[IDX(i, j)] = edge_cell || arena_point_solid(x, z, 0.05f);
        }
    for (int j = 0; j < WG_VZ; j++)
        for (int i = 0; i < WG_VX; i++) {
            float best = 9;
            for (int dj = -3; dj <= 3; dj++)
                for (int di = -3; di <= 3; di++) {
                    int a = clampi(i + di, 0, WG_VX - 1), b = clampi(j + dj, 0, WG_VZ - 1);
                    if (s_solid[IDX(a, b)]) best = minf(best, sqrtf((float)(di * di + dj * dj)) * WG_CELL);
                }
            s_edge[IDX(i, j)] = s_solid[IDX(i, j)] ? 1.0f : smoothstep(0.75f, 0.1f, best);
            // contact darkening at the foot of walls and under the pontoon lips
            s_shade[IDX(i, j)] = 1.0f - 0.32f * smoothstep(1.4f, 0.0f, best);
            s_sand[IDX(i, j)] = arena_shallow(vx(i), vz(j));
        }
    mb_begin(0);
    for (int j = 0; j < WG_VZ; j++)
        for (int i = 0; i < WG_VX; i++) mb_vert(v3(vx(i), 0, vz(j)), v3(0, 1, 0), rgba(30, 70, 90, 230));
    for (int j = 0; j < WG_NZ; j++)
        for (int i = 0; i < WG_NX; i++) {
            // skip cells buried under masonry: nobody can see them. a pontoon has open water below it
            if (arena_point_masonry(vx(i), vz(j)) && arena_point_masonry(vx(i + 1), vz(j)) && arena_point_masonry(vx(i), vz(j + 1)) &&
                arena_point_masonry(vx(i + 1), vz(j + 1)))
                continue;
            mb_quad(IDX(i, j + 1), IDX(i + 1, j + 1), IDX(i + 1, j), IDX(i, j));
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
            s_tmp[k] = sun;
            s_refl[k] = refl;
        }
    // soften the shadow edge a touch
    for (int j = 0; j < WG_VZ; j++)
        for (int i = 0; i < WG_VX; i++) {
            float a = 0, n = 0;
            for (int dj = -1; dj <= 1; dj++)
                for (int di = -1; di <= 1; di++) {
                    int a_i = clampi(i + di, 0, WG_VX - 1), a_j = clampi(j + dj, 0, WG_VZ - 1);
                    a += s_tmp[IDX(a_i, a_j)];
                    n += 1;
                }
            s_sun[IDX(i, j)] = a / n;
        }
    memset(s_tmp, 0, sizeof s_tmp);
    // each lantern: a soft warm pool at its foot, and a narrow streak where the surface mirrors it
    for (int k = 0; k < NV; k++) {
        float x = vx(k % WG_VX), z = vz(k / WG_VX);
        s_warm[k] = s_lref[k] = 0;
        for (int l = 0; l < g_arena.nlamps && !s_solid[k]; l++) {
            V3 L = g_arena.lamps[l];
            float dx = x - L.x, dz = z - L.z, ex = eye.x - L.x, ez = eye.z - L.z, el = sqrtf(ex * ex + ez * ez) + 1e-4f;
            s_warm[k] = minf(1, s_warm[k] + expf(-(dx * dx + dz * dz) * 0.22f));
            float along = (dx * ex + dz * ez) / el - el * L.y / (L.y + eye.y), across = (dx * ez - dz * ex) / el;
            float ka = along > 0 ? 0.16f : 0.8f;
            s_lref[k] = maxf(s_lref[k], expf(-across * across * 4.5f - along * along * ka));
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
    memset(s_foam, 0, sizeof s_foam);
    s_h = s_ha;
    s_hp = s_hb;
    s_steps = 0;
}

void water_step(void) {
    // explicit wave equation; the new field overwrites the previous one in place
    for (int j = 1; j < WG_VZ - 1; j++)
        for (int i = 1; i < WG_VX - 1; i++) {
            int k = IDX(i, j);
            if (s_solid[k]) {
                s_hp[k] = 0;
                continue;
            }
            float h = s_h[k];
            float lap = s_h[k - 1] + s_h[k + 1] + s_h[k - WG_VX] + s_h[k + WG_VX] - 4 * h;
            s_hp[k] = clampf(h + (h - s_hp[k]) * WAVE_DAMP + WAVE_A * lap, -DIP_MAX, 0.6f);
        }
    float* t = s_h;
    s_h = s_hp;
    s_hp = t;
    // foam spreads a little and fades
    for (int j = 1; j < WG_VZ - 1; j++)
        for (int i = 1; i < WG_VX - 1; i++) {
            int k = IDX(i, j);
            float f = s_foam[k] * (1 - 4 * FOAM_SPREAD) + (s_foam[k - 1] + s_foam[k + 1] + s_foam[k - WG_VX] + s_foam[k + WG_VX]) * FOAM_SPREAD;
            s_tmp[k] = s_solid[k] ? 0 : f * FOAM_KEEP;
        }
    for (int j = 1; j < WG_VZ - 1; j++) memcpy(&s_foam[IDX(1, j)], &s_tmp[IDX(1, j)], sizeof(float) * (WG_VX - 2));
    // the eddy carries the foam: sample upstream, and seed thin streaks off the jetty tips and corners
    if (g_arena.current > 0) {
        for (int j = 1; j < WG_VZ - 1; j++)
            for (int i = 1; i < WG_VX - 1; i++) {
                float cx, cz;
                arena_current(vx(i), vz(j), &cx, &cz);
                float sx = vx(i) - cx * DT * 2.0f, sz = vz(j) - cz * DT * 2.0f;
                int a, b;
                float fx, fz;
                if (!s_solid[IDX(i, j)] && cell_of(sx, sz, &a, &b, &fx, &fz)) {
                    int q = IDX(a, b);
                    s_tmp[IDX(i, j)] = lerpf(lerpf(s_foam[q], s_foam[q + 1], fx), lerpf(s_foam[q + WG_VX], s_foam[q + WG_VX + 1], fx), fz);
                } else {
                    s_tmp[IDX(i, j)] = s_foam[IDX(i, j)];
                }
            }
        for (int j = 1; j < WG_VZ - 1; j++) memcpy(&s_foam[IDX(1, j)], &s_tmp[IDX(1, j)], sizeof(float) * (WG_VX - 2));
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
    return h + hs * (1 - s_edge[IDX(i, j)] * 0.6f);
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

static float s_sx[NW + 1][WG_VX], s_cx[NW + 1][WG_VX], s_sz[NW + 1][WG_VZ], s_cz[NW + 1][WG_VZ];
static u8 s_sky[33][3];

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
}

static float s_bx[NW + 1][WG_VX], s_bxc[NW + 1][WG_VX];
static bool s_tables;

static void swell_tables(float t) {
    // spatial sines are fixed; time only rotates them, so a frame costs two trig calls per wave
    if (!s_tables) {
        for (int w = 0; w <= NW; w++) {
            float kx = w < NW ? SW[w][0] : 1.7f, kz = w < NW ? SW[w][1] : 2.3f;
            for (int i = 0; i < WG_VX; i++) {
                s_bx[w][i] = sinf(kx * vx(i));
                s_bxc[w][i] = cosf(kx * vx(i));
            }
            for (int j = 0; j < WG_VZ; j++) {
                s_sz[w][j] = sinf(kz * vz(j));
                s_cz[w][j] = cosf(kz * vz(j));
            }
        }
        s_tables = true;
    }
    for (int w = 0; w <= NW; w++) {
        float om = w < NW ? SW[w][2] : 1.4f, st = sinf(om * t), ct = cosf(om * t);
        for (int i = 0; i < WG_VX; i++) {
            s_sx[w][i] = s_bx[w][i] * ct + s_bxc[w][i] * st;
            s_cx[w][i] = s_bxc[w][i] * ct - s_bx[w][i] * st;
        }
    }
}

static void update_mesh(float t) {
    const Camera* cam = gfx_current_camera();
    V3 eye = v3_sub(cam->eye, g_org);
    swell_tables(t);
    const float deep[3] = {20, 72, 90}, mid[3] = {36, 112, 126};
    const float GX_ = g_glint_to.x, GZ_ = g_glint_to.z;
    const float foam[3] = {250, 232, 216};
    const float wall[3] = {96, 90, 92};
    const float LX = SUN_TO.x, LY = SUN_TO.y, LZ = SUN_TO.z;
    f32* pos = s_mesh->pos;
    u8* clr = s_mesh->clr;
    // half the rows each frame, alternating: every vertex refreshes at 30 hz, which the eye can't tell
    static u32 parity;
    parity ^= 1;
    for (int j = (int)parity; j < WG_VZ; j += 2) {
        float z = vz(j);
        float bz = 0.35f + 0.65f * saturate((z + ARENA_HZ) / (2 * ARENA_HZ));
        float row[3] = {lerpf(deep[0], mid[0], bz), lerpf(deep[1], mid[1], bz), lerpf(deep[2], mid[2], bz)};
        for (int i = 0; i < WG_VX; i++) {
            int k = IDX(i, j);
            float x = vx(i);
            float hs = 0, sdx = 0, sdz = 0;
            float body[3] = {row[0], row[1], row[2]};
            // over the sandbar the bottom shows through: turquoise where it shelves, then gold sand
            float sd = s_sand[k];
            if (sd > 0) {
                float u = saturate(sd * 2.2f), v = smoothstep(0.35f, 0.95f, sd) * 0.86f;
                static const float TURQ[3] = {74, 168, 158}, SAND[3] = {206, 178, 122};
                for (int c = 0; c < 3; c++) body[c] = lerpf(lerpf(body[c], TURQ[c], u * 0.8f), SAND[c], v);
            }
            for (int w = 0; w < NW; w++) {
                float sn = s_sx[w][i] * s_cz[w][j] + s_cx[w][i] * s_sz[w][j];
                float cs = s_cx[w][i] * s_cz[w][j] - s_sx[w][i] * s_sz[w][j];
                hs += SW[w][3] * sn;
                sdx += SW[w][3] * SW[w][0] * cs;
                sdz += SW[w][3] * SW[w][1] * cs;
            }
            float calm = 1 - s_edge[k] * 0.6f;
            hs *= calm;
            float gx = 0, gz = 0;
            if (i > 0 && i < WG_VX - 1 && j > 0 && j < WG_VZ - 1) {
                gx = (s_h[k + 1] - s_h[k - 1]) * (0.5f / WG_CELL);
                gz = (s_h[k + WG_VX] - s_h[k - WG_VX]) * (0.5f / WG_CELL);
            }
            float h = s_h[k] + hs;
            pos[k * 3 + 1] = h;
            // exaggerated slopes read better from the high camera
            float nx = -(gx * 2.6f + sdx * 3.0f * calm), nz = -(gz * 2.6f + sdz * 3.0f * calm);
            float ni = sk_rsqrt(nx * nx + 1 + nz * nz);
            float ny = ni;
            nx *= ni;
            nz *= ni;
            float px = x - eye.x, py = h - eye.y, pz = z - eye.z;
            float vi = sk_rsqrt(px * px + py * py + pz * pz);
            px *= vi;
            py *= vi;
            pz *= vi;
            float vn = px * nx + py * ny + pz * nz;
            float rx = px - 2 * vn * nx, ry = py - 2 * vn * ny, rz = pz - 2 * vn * nz;
            float c = saturate(-vn), oc = 1 - c;
            float shade = s_shade[k];
            // looking down into a harbour you see the water itself; the sky only takes over at grazing angles
            float fres = clampf(0.14f + 1.6f * oc * oc, 0, 0.62f) * (0.7f + 0.3f * shade);
            int e = (int)(saturate(ry) * 32.0f);
            float sr = s_sky[e][0], sg = s_sky[e][1], sb = s_sky[e][2];
            // the stonework mirrored at its foot, broken up by the ripples
            float rw = s_refl[k] * clampf(1.0f - (fabsf(nx) + fabsf(nz)) * 2.5f, 0.35f, 1.0f);
            sr += (wall[0] - sr) * rw;
            sg += (wall[1] - sg) * rw;
            sb += (wall[2] - sb) * rw;
            fres += (0.62f - fres) * rw;
            float ndl = nx * LX + ny * LY + nz * LZ - LY;
            // wave faces turned to the low sun catch warm light; backs fall into shadow
            float lit = 0.66f + 0.34f * s_sun[k];
            float k2 = shade * lit * clampf(1.0f + 1.5f * ndl * lit, 0.7f, 1.32f);
            float sp = saturate(rx * LX + ry * LY + rz * LZ);
            sp *= sp;
            sp *= sp;
            sp *= sp;
            sp *= sp;
            sp *= sp * 1.4f * s_sun[k];
            // the low sun reaches in from the west wall and lights only the ripples tilted toward it
            float bd = (x + 0.45f * z + 3.0f) * 0.14f;
            float tilt = saturate((nx * GX_ + nz * GZ_) * 9.0f - 0.1f);
            float sunny = expf(-bd * bd) * s_sun[k] * tilt, warm = s_warm[k] * (0.7f + 6.0f * nz);
            float r = (body[0] + (sr - body[0]) * fres) * k2 + sp * 255 + warm * 78, g = (body[1] + (sg - body[1]) * fres) * k2 + sp * 190 + warm * 46,
                  b = (body[2] + (sb - body[2]) * fres) * k2 + sp * 130 + warm * 16, gk = sunny * 0.42f;
            clr[k * 4] = (u8)clampf(r + (236 - r) * gk, 0, 255);
            clr[k * 4 + 1] = (u8)clampf(g + (156 - g) * gk, 0, 255);
            clr[k * 4 + 2] = (u8)clampf(b + (92 - b) * gk, 0, 255);
            clr[k * 4 + 3] = (u8)(saturate(maxf(sunny * 1.3f, s_lref[k] * (0.9f + 5.0f * (nx + nz)))) * 255);
            // foam: the sim's field plus the wash at every wall, at half scale to match the texture
            float wash = s_sx[NW][i] * s_cz[NW][j] + s_cx[NW][i] * s_sz[NW][j];
            float lap = s_solid[k] ? 0.0f : s_edge[k] * (0.60f + 0.30f * wash);
            if (sd > 0) lap = maxf(lap, (1 - fabsf(sd - 0.3f) * 5.0f) * (0.62f + 0.3f * wash));
            float fl = clampf(0.9f + 1.5f * ndl, 0.75f, 1.1f) * (0.74f + 0.26f * s_sun[k]) + 0.12f * s_warm[k];
            u8* fc = &s_foam_clr[k * 4];
            fc[0] = (u8)clampf(foam[0] * fl, 0, 255);
            fc[1] = (u8)clampf(foam[1] * fl, 0, 255);
            fc[2] = (u8)clampf(foam[2] * fl, 0, 255);
            fc[3] = (u8)(clampf(maxf(s_foam[k], lap), 0, 1.3f) * 127);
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
