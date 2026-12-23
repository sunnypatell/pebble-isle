// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// raft physics: two-point water drag (so shear and eddy lines turn the boat on their own),
// paddle strokes with a rhythm, rocks, banks, logs and rafts that answer with real impulses,
// and drops with a moment of air
#include "rapids.h"

Raft g_raft[MAX_RAFTS];
float g_catchup[MAX_RAFTS] = {1, 1, 1, 1};
int g_nraft;
float g_time;
PhysEvent g_ev[MAX_EVENTS];
int g_nev;

#define HULL_H      0.78f           // bow / stern drag points along the heading
#define K_FWD       0.85f
#define K_LAT       2.1f
#define K_TURN      4.0f
#define K_TURN_PULL 2.2f
#define K_TURN_BACK 8.5f
#define STROKE_J    1.05f           // speed a clean stroke adds relative to the water
#define THRUST_T    0.32f
#define BACK_ACC    1.7f
#define GRAVITY     18.0f
#define MASH_T      0.28f
#define HOLD_T      0.92f           // past the rhythm window, so someone who taps never gets a stroke from holding

void phys_event(int kind, int raft, int other, float power, V3 at) {
    if (g_nev >= MAX_EVENTS) return;
    PhysEvent* e = &g_ev[g_nev++];
    e->kind = kind;
    e->raft = raft;
    e->other = other;
    e->power = power;
    e->at = at;
}

void phys_reset_raft(Raft* r, float s, float d, float yaw_off) {
    memset(r, 0, sizeof *r);
    CSample c;
    crs_sample(s, &c);
    r->p = crs_point(s, d);
    r->yaw = c.th + yaw_off;
    r->aim_yaw = r->yaw;
    r->hint = (int)(s / CDS);
    r->s = r->prev_s = s;
    r->d = d;
    r->stroke_t = 2.0f;
    r->boof_t = 9.0f;
    r->bump_t = r->scrape_t = r->splash_t = r->wave_t = 9.0f;
}

static inline float fwd_x(const Raft* r) { return sinf(r->yaw); }
static inline float fwd_z(const Raft* r) { return cosf(r->yaw); }

// impulse at an offset (ox, oz) from the raft centre along the normal (nx, nz) pointing out of the obstacle
static float collide_static(Raft* r, float ox, float oz, float nx, float nz, float pen, float e, float mu) {
    r->p.x += nx * pen;
    r->p.z += nz * pen;
    float cvx = r->vx + r->w * oz, cvz = r->vz - r->w * ox;
    float vn = cvx * nx + cvz * nz;
    if (vn >= 0) return 0;
    float rn = oz * nx - ox * nz;
    float jn = -(1 + e) * vn / (1.0f / RAFT_MASS + rn * rn / RAFT_INERTIA);
    r->vx += jn * nx / RAFT_MASS;
    r->vz += jn * nz / RAFT_MASS;
    r->w += jn * rn / RAFT_INERTIA;
    // friction along the contact turns a glancing hit into a spin
    float tx = -nz, tz = nx;
    float vt = cvx * tx + cvz * tz;
    float rt = oz * tx - ox * tz;
    float jt = -vt / (1.0f / RAFT_MASS + rt * rt / RAFT_INERTIA);
    jt = clampf(jt, -mu * jn, mu * jn);
    r->vx += jt * tx / RAFT_MASS;
    r->vz += jt * tz / RAFT_MASS;
    r->w += jt * rt / RAFT_INERTIA;
    return -vn;
}

static void circle_offsets(const Raft* r, float* ox, float* oz) {
    float fx = fwd_x(r), fz = fwd_z(r);
    ox[0] = fx * RAFT_HALF; oz[0] = fz * RAFT_HALF;
    ox[1] = -fx * RAFT_HALF; oz[1] = -fz * RAFT_HALF;
}

static void hit_rocks(int i, Raft* r) {
    const Course* C = &g_crs;
    float ox[2], oz[2];
    circle_offsets(r, ox, oz);
    float best = 0;
    V3 at = r->p;
    for (int k = 0; k < C->nrock; k++) {
        const Rock* rk = &C->rock[k];
        if (fabsf(rk->s - r->s) > rk->r + 3.0f) continue;
        // ledge slabs just under the surface: the hull drags over them instead of stopping
        if (rk->h < 0.25f) {
            float dx = r->p.x - rk->x, dz = r->p.z - rk->z;
            if (dx * dx + dz * dz < (rk->r + RAFT_R * 0.6f) * (rk->r + RAFT_R * 0.6f)) {
                float k = 1.0f - 2.2f * DT * 0.5f;
                r->vx *= k;
                r->vz *= k;
                if (r->scrape_t > 0.4f) {
                    r->scrape_t = 0;
                    phys_event(EV_BANK, i, -1, 0.8f, v3(rk->x, r->p.y, rk->z));
                }
            }
            continue;
        }
        for (int c = 0; c < 2; c++) {
            float cx = r->p.x + ox[c], cz = r->p.z + oz[c];
            float dx = cx - rk->x, dz = cz - rk->z, d2 = dx * dx + dz * dz, rr = rk->r + RAFT_R;
            if (d2 >= rr * rr || d2 < 1e-6f) continue;
            float d = sqrtf(d2), nx = dx / d, nz = dz / d;
            // low slabs scrape more than they bounce
            bool slab = rk->h < 0.4f;
            float v = collide_static(r, ox[c] - nx * RAFT_R, oz[c] - nz * RAFT_R, nx, nz, rr - d, slab ? 0.2f : 0.42f, slab ? 0.55f : 0.3f);
            if (v > best) { best = v; at = v3(rk->x + nx * rk->r, r->p.y, rk->z + nz * rk->r); }
        }
    }
    if (best > 0.6f && r->bump_t > 0.18f) {
        r->bump_t = 0;
        r->rock_hits++;
        phys_event(EV_ROCK, i, -1, best, at);
    } else if (best > 0.05f && r->scrape_t > 0.35f) {
        r->scrape_t = 0;
        phys_event(EV_BANK, i, -1, best, at);
    }
}

static void hit_logs(int i, Raft* r) {
    const Course* C = &g_crs;
    float ox[2], oz[2];
    circle_offsets(r, ox, oz);
    for (int k = 0; k < C->nlog; k++) {
        const Log* l = &C->log[k];
        float ax = l->x1 - l->x0, az = l->z1 - l->z0, len2 = ax * ax + az * az;
        for (int c = 0; c < 2; c++) {
            float cx = r->p.x + ox[c], cz = r->p.z + oz[c];
            float t = saturate(((cx - l->x0) * ax + (cz - l->z0) * az) / maxf(len2, 1e-4f));
            float dx = cx - (l->x0 + ax * t), dz = cz - (l->z0 + az * t), d2 = dx * dx + dz * dz, rr = l->r + RAFT_R;
            if (d2 >= rr * rr || d2 < 1e-6f) continue;
            float d = sqrtf(d2), nx = dx / d, nz = dz / d;
            float v = collide_static(r, ox[c] - nx * RAFT_R, oz[c] - nz * RAFT_R, nx, nz, rr - d, 0.3f, 0.4f);
            if (v > 0.6f && r->bump_t > 0.2f) {
                r->bump_t = 0;
                phys_event(EV_LOG, i, k, v, v3(cx - nx * RAFT_R, l->y, cz - nz * RAFT_R));
            }
        }
    }
}

static void hit_banks(int i, Raft* r) {
    const Course* C = &g_crs;
    CSample c;
    crs_sample(r->s, &c);
    float nlx = c.tz, nlz = -c.tx;
    float ox[2], oz[2];
    circle_offsets(r, ox, oz);
    float best = 0;
    for (int k = 0; k < 2; k++) {
        float dc = r->d + ox[k] * nlx + oz[k] * nlz;
        float lim = c.hw - RAFT_R + 0.15f;
        if (fabsf(dc) > lim) {
            float sg = signf(dc);
            float v = collide_static(r, ox[k] + sg * nlx * RAFT_R, oz[k] + sg * nlz * RAFT_R, -sg * nlx, -sg * nlz, fabsf(dc) - lim, 0.25f, 0.35f);
            best = maxf(best, v);
        }
        // islands: a capsule along the channel
        for (int j = 0; j < C->nisland; j++) {
            const Island* is = &C->island[j];
            float sc = r->s + ox[k] * c.tx + oz[k] * c.tz;
            float ss = clampf(sc, is->s0, is->s1);
            float ds = sc - ss, dd = dc - is->d;
            float dist = sqrtf(ds * ds + dd * dd), rr = is->r + RAFT_R;
            if (dist >= rr || dist < 1e-4f) continue;
            float ns = ds / dist, nd = dd / dist;
            float nx = c.tx * ns + nlx * nd, nz = c.tz * ns + nlz * nd;
            float v = collide_static(r, ox[k] - nx * RAFT_R, oz[k] - nz * RAFT_R, nx, nz, rr - dist, 0.3f, 0.35f);
            best = maxf(best, v);
        }
    }
    if (best > 0.9f && r->bump_t > 0.25f) {
        r->bump_t = 0;
        phys_event(EV_ROCK, i, -2, best * 0.8f, r->p);
    } else if (best > 0.1f && r->scrape_t > 0.4f) {
        r->scrape_t = 0;
        phys_event(EV_BANK, i, -1, best, r->p);
    }
}

static void hit_rafts(void) {
    for (int i = 0; i < g_nraft; i++)
        for (int j = i + 1; j < g_nraft; j++) {
            Raft *a = &g_raft[i], *b = &g_raft[j];
            if (a->scoop_t > 0 || b->scoop_t > 0 || a->air != b->air) continue;
            if (fabsf(a->s - b->s) > 3.5f) continue;
            float aox[2], aoz[2], box[2], boz[2];
            circle_offsets(a, aox, aoz);
            circle_offsets(b, box, boz);
            float best = 0;
            for (int ca = 0; ca < 2; ca++)
                for (int cb = 0; cb < 2; cb++) {
                    float dx = (b->p.x + box[cb]) - (a->p.x + aox[ca]), dz = (b->p.z + boz[cb]) - (a->p.z + aoz[ca]);
                    float d2 = dx * dx + dz * dz, rr = RAFT_TUBE_R * 2;
                    if (d2 >= rr * rr || d2 < 1e-6f) continue;
                    float d = sqrtf(d2), nx = dx / d, nz = dz / d, pen = rr - d;
                    a->p.x -= nx * pen * 0.5f; a->p.z -= nz * pen * 0.5f;
                    b->p.x += nx * pen * 0.5f; b->p.z += nz * pen * 0.5f;
                    float rax = aox[ca] + nx * RAFT_TUBE_R, raz = aoz[ca] + nz * RAFT_TUBE_R;
                    float rbx = box[cb] - nx * RAFT_TUBE_R, rbz = boz[cb] - nz * RAFT_TUBE_R;
                    float vax = a->vx + a->w * raz, vaz = a->vz - a->w * rax;
                    float vbx = b->vx + b->w * rbz, vbz = b->vz - b->w * rbx;
                    float vn = (vbx - vax) * nx + (vbz - vaz) * nz;
                    if (vn >= 0) continue;
                    float rna = raz * nx - rax * nz, rnb = rbz * nx - rbx * nz;
                    // rubber on rubber: bouncy
                    float jn = -(1 + 0.55f) * vn / (2.0f / RAFT_MASS + rna * rna / RAFT_INERTIA + rnb * rnb / RAFT_INERTIA);
                    a->vx -= jn * nx; a->vz -= jn * nz; a->w -= jn * rna / RAFT_INERTIA;
                    b->vx += jn * nx; b->vz += jn * nz; b->w += jn * rnb / RAFT_INERTIA;
                    best = maxf(best, -vn);
                }
            if (best > 0.5f && (a->bump_t > 0.2f || b->bump_t > 0.2f)) {
                a->bump_t = b->bump_t = 0;
                phys_event(EV_RAFT, i, j, best, v3_lerp(a->p, b->p, 0.5f));
            }
        }
}

static void paddle(int i, Raft* r, const Flow* f, float dt) {
    r->stroke_t += dt;
    r->boof_t += dt;
    bool easy = !r->stroke && r->hold && r->stroke_t >= HOLD_T;
    if ((r->stroke || easy) && !r->air && r->scoop_t <= 0) {
        float t = r->stroke_t, pow;
        if (easy) { pow = 0.9f; r->cadence += (0.5f - r->cadence) * 0.5f; }
        else if (t < MASH_T) { pow = 0.15f; r->cadence = maxf(0, r->cadence - 0.3f); r->mashed++; }
        else if (t < STROKE_LO) { pow = 0.65f; r->cadence = maxf(0, r->cadence - 0.1f); }
        else if (t < STROKE_HI) { pow = 1.0f; r->cadence = minf(1, r->cadence + 0.2f); r->good_strokes++; }
        else if (t < 1.5f) { pow = 0.9f; r->cadence = maxf(0, r->cadence - 0.05f); }
        else { pow = 0.85f; r->cadence = maxf(0, r->cadence - 0.2f); }
        // a crew in someone's slipstream pulls a little easier
        r->stroke_pow = STROKE_J * pow * (0.8f + 0.45f * r->cadence) * (1.0f + 0.12f * r->draft) * g_catchup[i];
        r->thrust_t = THRUST_T;
        r->stroke_t = 0;
        r->boof_t = 0;
        r->strokes++;
        // building charge in an eddy, released by paddling across the eddy line
        if (f->eddy > 0.45f) r->eddy_charge = minf(1.0f, r->eddy_charge + 0.3f * pow);
        phys_event(EV_STROKE, i, -1, pow, r->p);
    }
    // one press is one stroke, however many substeps this frame has
    r->stroke = false;
    if (r->stroke_t > 1.6f) r->cadence = maxf(0, r->cadence - 0.3f * dt);
    if (r->thrust_t > 0) {
        float k = sinf(PI_F * (1 - r->thrust_t / THRUST_T));
        float acc = r->stroke_pow * k * (PI_F / (2 * THRUST_T));
        r->vx += fwd_x(r) * acc * dt;
        r->vz += fwd_z(r) * acc * dt;
        r->thrust_t -= dt;
    }
    if (r->back && !r->air && r->scoop_t <= 0) {
        r->vx -= fwd_x(r) * BACK_ACC * dt;
        r->vz -= fwd_z(r) * BACK_ACC * dt;
    }
}

static void steer(Raft* r, float dt) {
    if (r->air || r->scoop_t > 0) return;
    float err = r->aim_valid ? wrap_pi(r->aim_yaw - r->yaw) : 0;
    float k = K_TURN + (r->thrust_t > 0 ? K_TURN_PULL : 0) + (r->back ? K_TURN_BACK : 0);
    r->w += k * clampf(err, -1.0f, 1.0f) * dt;
}

// two drag points: the water drags bow and stern separately, which also turns the raft in shear
static void water_drag(Raft* r, int* hint, float dt) {
    float fx = fwd_x(r), fz = fwd_z(r), sx = fz, sz = -fx;
    float ax = 0, az = 0, tau = 0;
    float k_fwd = K_FWD;
    for (int c = 0; c < 2; c++) {
        float off = c ? -HULL_H : HULL_H;
        float ox = fx * off, oz = fz * off;
        Flow f;
        crs_flow(r->p.x + ox, r->p.z + oz, hint, &f);
        float pvx = r->vx + r->w * oz, pvz = r->vz - r->w * ox;
        float rx = f.vx - pvx, rz = f.vz - pvz;
        float rf = rx * fx + rz * fz, rl = rx * sx + rz * sz;
        // moving faster than the water: a slipstream eases the drag
        float kf = rf < 0 ? k_fwd * (1.0f - 0.3f * r->draft) : k_fwd;
        float Fx = (fx * rf * kf + sx * rl * K_LAT) * 0.5f, Fz = (fz * rf * kf + sz * rl * K_LAT) * 0.5f;
        ax += Fx;
        az += Fz;
        tau += oz * Fx - ox * Fz;
    }
    r->vx += ax / RAFT_MASS * dt;
    r->vz += az / RAFT_MASS * dt;
    r->w += tau / RAFT_INERTIA * dt;
}

static void gates(int i, Raft* r) {
    const Course* C = &g_crs;
    for (int k = 0; k < C->ngate; k++) {
        const Gate* g = &C->gate[k];
        if (r->gate_mask & (1u << k)) continue;
        if (r->prev_s < g->s && r->s >= g->s && fabsf(r->d - g->d) < g->hw + 0.15f) {
            r->gate_mask |= 1u << k;
            r->gates++;
            // a speed gate: a shove down the river
            r->vx += fwd_x(r) * 1.1f;
            r->vz += fwd_z(r) * 1.1f;
            phys_event(EV_GATE, i, k, 1, v3(g->x, g->y, g->z));
        }
    }
}

static void branches(int i, Raft* r) {
    const Course* C = &g_crs;
    for (int k = 0; k < C->nbranch; k++) {
        const Branch* b = &C->branch[k];
        if (r->prev_s < b->s && r->s >= b->s && r->d > b->d0 - 0.5f && r->d < b->d1 + 0.5f) {
            r->branch_t = 0.9f;
            r->vx *= 0.82f;
            r->vz *= 0.82f;
            r->w += (r->d > (b->d0 + b->d1) * 0.5f ? 0.6f : -0.6f);
            phys_event(EV_BRANCH, i, k, 1, v3(r->p.x, r->p.y + 1.2f, r->p.z));
        }
    }
}

static void waves(int i, Raft* r, float dt) {
    const Course* C = &g_crs;
    CSample c;
    crs_sample(r->s, &c);
    for (int k = 0; k < C->nwave; k++) {
        const Waves* w = &C->wave[k];
        if (r->s < w->s0 || r->s > w->s1) continue;
        float q = r->d / maxf(c.hw, 1.0f);
        float env = smoothstep(w->s0, w->s0 + 3, r->s) * (1 - smoothstep(w->s1 - 3, w->s1, r->s)) * saturate(1.0f - q * q);
        float slope = w->amp * env * TAU_F / w->len * cosf(crs_wave_phase(w, r->s, q));
        // down the face of each wave and up the back of the next
        r->vx -= c.tx * slope * 5.0f * dt;
        r->vz -= c.tz * slope * 5.0f * dt;
        // taken broadside, a wave trips the raft further round
        float rel = wrap_pi(r->yaw - c.th);
        float side = fabsf(rel);
        if (side > 0.75f && side < 2.4f && env > 0.4f) {
            r->w += signf(rel) * 1.6f * env * w->amp * dt * 3.0f;
            if (r->wave_t > 0.6f && slope > 0.2f) {
                r->wave_t = 0;
                phys_event(EV_WAVE, i, k, env * w->amp, r->p);
            }
        }
        r->heave_v += slope * 0.35f * maxf(0.5f, r->speed * 0.25f) * dt * 8.0f;
    }
}

static void drops(int i, Raft* r, float dt) {
    if (!r->air) {
        int k = crs_drop_at(r->prev_s, r->s);
        if (k >= 0) {
            const Drop* p = &g_crs.drop[k];
            r->air = true;
            r->air_t = 0;
            r->air_h = p->h;
            r->boofed = r->boof_t < 0.34f;
            r->vy = r->boofed ? 2.3f : 0.5f;
            if (r->boofed) {
                r->boofs++;
                r->vx += fwd_x(r) * 0.6f;
                r->vz += fwd_z(r) * 0.6f;
            }
            phys_event(EV_DROP_AIR, i, k, p->h, r->p);
        }
        return;
    }
    r->air_t += dt;
    r->vy -= GRAVITY * dt;
    r->p.y += r->vy * dt;
    float wy = crs_water_y(r->s);
    if (r->p.y <= wy) {
        float impact = -r->vy;
        r->p.y = wy;
        r->air = false;
        float keep = r->boofed ? 0.95f : 0.72f;
        r->vx *= keep;
        r->vz *= keep;
        r->heave_v = -impact * 0.22f;
        r->vy = 0;
        phys_event(EV_SPLASHDOWN, i, r->boofed, impact, r->p);
    }
}

// behind the falling water is rock: a crew the hole pulls back stays clear of it
#define LEDGE_R 1.3f
static void ledges(Raft* r, float dt) {
    for (int k = 0; k < g_crs.ndrop; k++) {
        float in = g_crs.drop[k].s + LEDGE_R - r->s;
        if (in <= 0 || in > LEDGE_R) continue;
        CSample c;
        crs_sample(r->s, &c);
        float up = minf(r->vx * c.tx + r->vz * c.tz, 0.0f), push = in * 10.0f * dt;
        r->vx -= c.tx * up;
        r->vz -= c.tz * up;
        r->p.x += c.tx * push;
        r->p.z += c.tz * push;
    }
}

static void raft_step(int i, Raft* r, float dt) {
    r->bump_t += dt;
    r->scrape_t += dt;
    r->splash_t += dt;
    r->wave_t += dt;
    r->branch_t = maxf(0, r->branch_t - dt);
    if (r->scoop_t > 0) return;
    Flow f;
    crs_flow(r->p.x, r->p.z, &r->hint, &f);
    paddle(i, r, &f, dt);
    if (!r->air) {
        steer(r, dt);
        int h = r->hint;
        water_drag(r, &h, dt);
        waves(i, r, dt);
        // the hole below a ledge holds a slow raft, but always lets go in the end
        if (f.hole > 0.2f) r->spin_t += dt * 0.5f;
        // peel out: carry eddy charge across the line with a fresh stroke for a slingshot
        if (f.eddy > 0.45f) r->eddy_t += dt;
        else {
            if (r->eddy_charge > 0.45f && r->eddy_t > 0.4f && r->stroke_t < 0.45f) {
                float k = r->eddy_charge;
                r->vx += fwd_x(r) * 1.7f * k;
                r->vz += fwd_z(r) * 1.7f * k;
                r->peels++;
                phys_event(EV_PEEL, i, -1, k, r->p);
                r->eddy_charge = 0;
            }
            if (f.eddy < 0.15f) r->eddy_t = 0;
            r->eddy_charge = maxf(0, r->eddy_charge - 0.35f * dt);
        }
    }
    // integrate
    r->p.x += r->vx * dt;
    r->p.z += r->vz * dt;
    r->yaw = wrap_pi(r->yaw + r->w * dt);
    r->prev_s = r->s;
    crs_project(r->p.x, r->p.z, &r->hint, &r->s, &r->d);
    drops(i, r, dt);
    if (!r->air) {
        crs_flow(r->p.x, r->p.z, &r->hint, &f);
        // a damped spring rides the hull on the surface
        r->heave_v += (-r->heave * 60.0f - r->heave_v * 7.0f) * dt;
        r->heave += r->heave_v * dt;
        r->p.y = f.y + r->heave;
        hit_rocks(i, r);
        hit_logs(i, r);
        hit_banks(i, r);
        ledges(r, dt);
        gates(i, r);
        branches(i, r);
    }
    float sp = sqrtf(r->vx * r->vx + r->vz * r->vz);
    r->speed = approach(r->speed, sp, 6.0f);
    // pinned on a rock, log or island nose: the crew works it off, harder the longer it sits
    r->stuck_t = (!r->air && r->speed < 0.5f && !r->finished && r->scoop_t <= 0) ? r->stuck_t + dt : maxf(0.0f, r->stuck_t - dt * 2.0f);
    if (r->stuck_t <= 0) r->unpin_side = 0;
    if (r->stuck_t > 1.2f) {
        CSample c;
        crs_sample(r->s, &c);
        float to_mid = r->d > 0 ? -1.0f : 1.0f;
        for (int k = 0; k < g_crs.nisland; k++) {
            const Island* is = &g_crs.island[k];
            if (r->s > is->s0 - is->r - 3 && r->s < is->s1) to_mid = r->d >= is->d ? 1.0f : -1.0f;
        }
        // pick a side once and keep it, so a raft dead on an island's nose never dithers
        if (r->unpin_side == 0) r->unpin_side = to_mid;
        to_mid = r->unpin_side;
        float px = c.tz * to_mid, pz = -c.tx * to_mid;
        for (int k = 0; k < g_crs.nrock; k++) {
            const Rock* rk = &g_crs.rock[k];
            float dx = r->p.x - rk->x, dz = r->p.z - rk->z, dd = sqrtf(dx * dx + dz * dz);
            if (dd < rk->r + RAFT_R + 1.0f && dd > 0.01f) { px = dx / dd; pz = dz / dd; break; }
        }
        for (int k = 0; k < g_crs.nlog; k++) {
            const Log* l = &g_crs.log[k];
            float ax = l->x1 - l->x0, az = l->z1 - l->z0, len = sqrtf(ax * ax + az * az);
            float t = saturate(((r->p.x - l->x0) * ax + (r->p.z - l->z0) * az) / maxf(len * len, 1e-4f));
            float dx = r->p.x - (l->x0 + ax * t), dz = r->p.z - (l->z0 + az * t), dd = sqrtf(dx * dx + dz * dz);
            // slide along the log toward its tip and round it
            if (dd < l->r + RAFT_R + 1.0f) { px = ax / len; pz = az / len; break; }
        }
        float k = minf(r->stuck_t - 1.2f, 3.0f);
        r->vx += (px * 4.5f + c.tx * 1.2f) * (1.0f + k) * dt;
        r->vz += (pz * 4.5f + c.tz * 1.2f) * (1.0f + k) * dt;
        if (r->stuck_t > 5.0f) {
            r->p.x += px * 1.5f * dt;
            r->p.z += pz * 1.5f * dt;
        }
        if (r->scrape_t > 0.5f) {
            r->scrape_t = 0;
            phys_event(EV_BANK, i, -1, 0.6f, r->p);
        }
    }
    // spinning faster than a lazy turn makes the crew dizzy
    if (fabsf(r->w) > 2.2f) r->spin_t += dt;
    else r->spin_t = maxf(0, r->spin_t - dt * 0.7f);
    // keep everything finite whatever happens
    if (!(fabsf(r->vx) < 40) || !(fabsf(r->vz) < 40)) { r->vx = r->vz = 0; }
    if (!(fabsf(r->w) < 20)) r->w = 0;
}

static void drafting(void) {
    for (int i = 0; i < g_nraft; i++) {
        Raft* r = &g_raft[i];
        float best = 0;
        for (int j = 0; j < g_nraft; j++) {
            if (j == i) continue;
            const Raft* o = &g_raft[j];
            float ds = o->s - r->s, dd = fabsf(o->d - r->d);
            if (ds > 1.4f && ds < 5.0f && dd < 1.4f) best = maxf(best, (1 - dd / 1.4f) * (1 - fabsf(ds - 2.6f) / 2.6f));
        }
        r->draft = approach(r->draft, saturate(best * 1.6f), 4.0f);
    }
}

void phys_step(float dt) {
    drafting();
    for (int i = 0; i < g_nraft; i++) raft_step(i, &g_raft[i], dt);
    hit_rafts();
}
