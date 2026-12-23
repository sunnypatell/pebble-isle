// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// bumper bay simulation: the crumbling raft, tube physics, falls and hazards
#include "bumper.h"
#include "../../core/audio.h"
#include "../../core/fx.h"
#include "../../core/input.h"
#include "../../core/test.h"

#include <stdio.h>

BbGame bb;

static const float RING_R[BB_RINGS + 1] = {0, 1.35f, 2.75f, 4.2f, 5.6f, BB_RAFT_R};
static const int RING_N[BB_RINGS] = {1, 5, 8, 11, 14};

#define WOBBLE_T      1.3f
#define WOBBLE_T_SD   0.6f
#define DROP_T        1.8f
#define BALL_R        0.62f
#define RESTITUTION   0.6f
#define DASH_BONUS    1.8f
#define STUN_PER_DV   0.04f
#define STUN_DRAG     1.8f
#define SWIM_Y        (-0.18f)   // a tube afloat, about half of it clear of the water

static const GXColor SPLASH_C = {232, 246, 252, 255};

// ---------------------------------------------------------------- helpers

static V3 flat(V3 v) { return v3(v.x, 0, v.z); }
static V3 clamp_len(V3 v, float m) {
    float l = v3_len(v);
    return l > m && l > 1e-6f ? v3_scale(v, m / l) : v;
}

void bb_callout(int slot, const char* text) {
    BbCall* p = &bb.call[slot & 3];
    snprintf(p->text, sizeof p->text, "%s", text);
    p->age = 0;
    p->live = true;
}

void bb_sfx_at(int id, float vol, float pitch, V3 pos) {
    // pile-ups trigger dozens of identical sounds: keep the loudest, drop repeats inside 3 frames and cap the frame
    u32 f = (u32)(bb.time * 60.0f + 0.5f) + 1;
    if (f != bb.snd_frame) { bb.snd_frame = f; bb.snd_n = 0; }
    if (id < 0 || id >= SFX_COUNT) return;
    if (bb.snd_last[id] && f - bb.snd_last[id] < 3 && vol <= bb.snd_vol[id]) return;
    if (bb.snd_n >= 4) return;
    bb.snd_n++;
    bb.snd_last[id] = f;
    bb.snd_vol[id] = vol;
    float x, y, pan = 0;
    if (bb_project(pos, &x, &y)) pan = clampf((x / UI_W) * 2 - 1, -1, 1) * 0.7f;
    sfx_play((SfxId)id, vol, pitch, pan);
}

void bb_rumble(int slot, int frames) {
    if (slot >= 0 && slot < bb.n && bb.setup.human[slot]) input_rumble(bb.setup.pad[slot], frames);
}

static V3 W(V3 bay) { return v3_add(bb.C, bay); }

void bb_ping(V3 at, GXColor c, float size, float life) {
    bb.ping[bb.n_pings++ % BB_PINGS] = (BbPing){at, c, size, life, bb.time};
}

// droplets thrown up and outwards
static void spray(V3 at, int n, float speed, float size) {
    for (int i = 0; i < n; i++) {
        float a = rng_range(&bb.rng, 0, TAU_F), up = rng_range(&bb.rng, 0.5f, 1), out = 0.75f * sqrtf(1 - up * up);
        float v = speed * rng_range(&bb.rng, 0.55f, 1.1f);
        fx_spawn(FX_SPLASH, W(at), v3(cosf(a) * out * v, up * v, sinf(a) * out * v), SPLASH_C, size * rng_range(&bb.rng, 0.6f, 1.2f),
                 rng_range(&bb.rng, 0.5f, 0.9f));
    }
}

// size 1 = a rider in a tube
static void splash(V3 at, float size) {
    bb.splash[bb.n_splashes++ % BB_SPLASHES] = (BbSplash){v3(at.x, 0, at.z), size, bb.time};
    spray(v3(at.x, 0.1f, at.z), 8 + (int)(14 * size), 3.2f + 3.2f * size, 0.13f + 0.05f * size);
}

bool bb_in_power_window(const BbPlayer* p) {
    return p->charging && p->held_t >= BB_CHARGE_T && p->held_t <= BB_CHARGE_T + BB_POWER_WIN;
}

// ---------------------------------------------------------------- raft

static void remove_sector(int k, int s) {
    if (k < 0 || k >= BB_RINGS || s < 0 || s >= bb.ring[k].n) return;
    bb.ring[k].seg[s].state = SEG_GONE;
}

// removes every sector of ring k whose center angle falls in [a0, a1] (radians, wrapping)
static void remove_arc(int k, float a0, float a1) {
    for (int s = 0; s < bb.ring[k].n; s++) {
        float a = wrap_pi(bb_sector_angle(k, s) - a0);
        if (a < 0) a += TAU_F;
        float span = a1 - a0;
        if (span < 0) span += TAU_F;
        if (a <= span) remove_sector(k, s);
    }
}

static void apply_shape(int shape) {
    float base = atan2f(bb.fwd.z, bb.fwd.x);
    switch (shape) {
        case SHAPE_SMALL:
            for (int s = 0; s < bb.ring[4].n; s++) remove_sector(4, s);
            break;
        case SHAPE_TINY:
            for (int k = 3; k < BB_RINGS; k++)
                for (int s = 0; s < bb.ring[k].n; s++) remove_sector(k, s);
            break;
        case SHAPE_RING:
            remove_sector(0, 0);
            for (int s = 0; s < bb.ring[1].n; s++) remove_sector(1, s);
            break;
        case SHAPE_CRESCENT:
            // the far half of the outer rings is gone, leaving a wide moon facing the camera
            for (int k = 2; k < BB_RINGS; k++) remove_arc(k, base - 1.25f, base + 1.25f);
            break;
        case SHAPE_ISLANDS:
            // ring 3 survives only in three bridges, ring 4 in three pads beyond them
            for (int s = 0; s < bb.ring[3].n; s++)
                if (s % 4 != 0) remove_sector(3, s);
            for (int s = 0; s < bb.ring[4].n; s++) {
                float a = bb_sector_angle(4, s);
                bool keep = false;
                for (int q = 0; q < bb.ring[3].n; q += 4)
                    if (fabsf(wrap_pi(a - bb_sector_angle(3, q))) < 0.3f) keep = true;
                if (!keep) remove_sector(4, s);
            }
            break;
        case SHAPE_STAR:
            for (int s = 0; s < bb.ring[4].n; s++)
                if (s % 2) remove_sector(4, s);
            for (int s = 0; s < bb.ring[3].n; s++)
                if (s % 3 == 1) remove_sector(3, s);
            break;
        default: break;
    }
}

void bb_raft_reset(int shape) {
    for (int k = 0; k < BB_RINGS; k++) {
        BbRing* r = &bb.ring[k];
        r->r0 = RING_R[k];
        r->r1 = RING_R[k + 1];
        r->n = RING_N[k];
        r->off = k * 0.31f;
        for (int s = 0; s < BB_MAX_SECT; s++) {
            r->seg[s].state = s < r->n ? SEG_SOLID : SEG_GONE;
            r->seg[s].t = 0;
            r->seg[s].shade = 1.0f;
        }
    }
    bb.core_r = RING_R[1];
    apply_shape(shape);
    bb.tilt = bb.tilt_v = v3(0, 0, 0);
    bb.bob = bb.bob_v = 0;
}

void bb_ring_polar(int k, float x, float z, int* sector) {
    const BbRing* r = &bb.ring[k];
    float a = atan2f(z, x) - r->off;   // off stays under half a turn, so one wrap is enough
    if (a < 0) a += TAU_F;
    *sector = clampi((int)(a / (TAU_F / r->n)), 0, r->n - 1);
}

float bb_sector_angle(int k, int s) { return bb.ring[k].off + (s + 0.5f) * TAU_F / bb.ring[k].n; }

static bool seg_holds(const BbSeg* s, bool safe) {
    switch (s->state) {
        case SEG_SOLID: return true;
        case SEG_WOBBLE: return !safe;
        case SEG_DROP: return !safe && s->t < 0.08f;
        default: return false;
    }
}

static bool support(float x, float z, bool safe) {
    float r2 = x * x + z * z;
    if (r2 >= BB_RAFT_R * BB_RAFT_R) return false;
    float r = sqrtf(r2);
    if (r < RING_R[1]) return r < bb.core_r && seg_holds(&bb.ring[0].seg[0], safe);
    for (int k = 1; k < BB_RINGS; k++) {
        if (r < RING_R[k + 1]) {
            int s;
            bb_ring_polar(k, x, z, &s);
            return seg_holds(&bb.ring[k].seg[s], safe);
        }
    }
    return false;
}

bool bb_supported(float x, float z) { return support(x, z, false); }
bool bb_supported_safe(float x, float z) { return support(x, z, true); }

float bb_outer_radius(void) {
    for (int k = BB_RINGS - 1; k >= 1; k--)
        for (int s = 0; s < bb.ring[k].n; s++)
            if (bb.ring[k].seg[s].state != SEG_GONE) return RING_R[k + 1];
    return bb.core_r;
}

// everything within this radius stands firm, so a probe in there needs no closer look
static float firm_radius(void) {
    float r = 0;
    for (int k = 0; k < BB_RINGS; k++) {
        for (int s = 0; s < bb.ring[k].n; s++)
            if (bb.ring[k].seg[s].state != SEG_SOLID) return r;
        r = k ? RING_R[k + 1] : minf(bb.core_r, RING_R[1]);
        if (r < RING_R[k + 1]) break;
    }
    return r;
}

float bb_edge_dist(V3 p, V3* away) {
    static float cs[16], sn[16];
    static bool init;
    if (!init) {
        for (int d = 0; d < 16; d++) { cs[d] = cosf(d * TAU_F / 16); sn[d] = sinf(d * TAU_F / 16); }
        init = true;
    }
    float best = 9, firm = maxf(firm_radius() - 0.01f, 0), firm2 = firm * firm;
    V3 push = v3(0, 0, 0);
    if (!bb_supported_safe(p.x, p.z)) best = 0;
    for (int d = 0; d < 16; d++) {
        float hit = 9;
        for (float s = 0.35f; s <= 3.5f; s += 0.35f) {
            float x = p.x + cs[d] * s, z = p.z + sn[d] * s;
            if (x * x + z * z >= firm2 && !bb_supported_safe(x, z)) { hit = s; break; }
        }
        if (hit < best) best = hit;
        if (hit < 9) push = v3_add(push, v3_scale(v3(-cs[d], 0, -sn[d]), 1.0f / (hit * hit)));
    }
    if (away) {
        *away = v3_norm(push);
        if (v3_len(*away) < 0.5f) *away = v3_norm(v3(-p.x, 0, -p.z));
    }
    return best;
}

static void warn_sector(int k, int s) {
    BbSeg* g = &bb.ring[k].seg[s];
    g->state = SEG_WOBBLE;
    g->t = 0;
    float a = bb_sector_angle(k, s), rm = 0.5f * (bb.ring[k].r0 + bb.ring[k].r1);
    bb_sfx_at(SFX_STEP, 0.6f, 0.55f, v3(cosf(a) * rm, BB_DECK_Y, sinf(a) * rm));
}

static bool pick_and_warn(int k) {
    BbRing* r = &bb.ring[k];
    int cand[BB_MAX_SECT], nc = 0, adj[BB_MAX_SECT], na = 0;
    for (int s = 0; s < r->n; s++) {
        if (r->seg[s].state != SEG_SOLID) continue;
        cand[nc++] = s;
        int l = (s + r->n - 1) % r->n, rr = (s + 1) % r->n;
        if (r->seg[l].state != SEG_SOLID || r->seg[rr].state != SEG_SOLID) adj[na++] = s;
    }
    if (!nc) return false;
    int s = (na && rng_f(&bb.rng) < 0.55f) ? adj[rng_int(&bb.rng, na)] : cand[rng_int(&bb.rng, nc)];
    warn_sector(k, s);
    return true;
}

static int solid_count(int k) {
    int c = 0;
    for (int s = 0; s < bb.ring[k].n; s++) c += bb.ring[k].seg[s].state == SEG_SOLID;
    return c;
}

void bb_raft_update(float dt, bool live) {
    for (int k = 0; k < BB_RINGS; k++)
        for (int s = 0; s < bb.ring[k].n; s++) {
            BbSeg* g = &bb.ring[k].seg[s];
            if (g->state == SEG_GONE) continue;
            g->t += dt;
            float a = bb_sector_angle(k, s), rm = 0.5f * (bb.ring[k].r0 + bb.ring[k].r1);
            V3 at = v3(cosf(a) * rm, BB_DECK_Y, sinf(a) * rm);
            if (g->state == SEG_WOBBLE) {
                float lim = bb.sudden ? WOBBLE_T_SD : WOBBLE_T;
                if (rng_f(&bb.rng) < 0.06f)
                    fx_spawn(FX_PUFF, W(v3_add(at, v3(rng_range(&bb.rng, -0.5f, 0.5f), 0.05f, rng_range(&bb.rng, -0.5f, 0.5f)))),
                             v3(0, 0.6f, 0), rgba(210, 190, 160, 170), 0.3f, 0.5f);
                if (g->t >= lim) {
                    g->state = SEG_DROP;
                    g->t = 0;
                    bb_sfx_at(SFX_BREAK, 0.8f, rng_range(&bb.rng, 0.85f, 1.1f), at);
                    fx_burst(FX_PUFF, W(at), 5, 1.4f, rgba(220, 200, 170, 200), 0.45f);
                    bb.ev_collapse = true;
                    bb.tilt_v = v3_add(bb.tilt_v, v3_scale(v3(cosf(a), 0, sinf(a)), 0.05f));
                }
            } else if (g->state == SEG_DROP) {
                if (g->t - dt < 0.55f && g->t >= 0.55f) {
                    V3 w = v3(cosf(a) * (rm + 0.6f), 0, sinf(a) * (rm + 0.6f));
                    splash(w, 0.7f);
                    bb_sfx_at(SFX_SPLASH, 0.45f, 1.25f, w);
                }
                if (g->t >= DROP_T) g->state = SEG_GONE;
            }
        }

    if (!live) return;
    if (!bb.sudden) {
        // ring 3 follows ring 4 by six seconds; a small raft starts without ring 4, so it goes first
        bool small = bb.mode == MODE_LADDER && bb.stage->shape == SHAPE_SMALL;
        float t0 = bb.shrink_at, t1 = bb.shrink_at + (small ? 0.0f : 6.0f);
        if (bb.round_t >= t0 && bb.round_t >= bb.shrink_t) {
            int k = solid_count(4) ? 4 : (bb.round_t >= t1 ? 3 : -1);
            if (k == 4 && bb.round_t >= t1 && solid_count(3) && rng_f(&bb.rng) < 0.4f) k = 3;
            if (k >= 0 && pick_and_warn(k)) bb.shrink_t = bb.round_t + (k == 4 ? 0.7f : 0.8f);
            else bb.shrink_t = bb.round_t + 0.5f;
        }
    } else {
        bb.sudden_t += dt;
        if (bb.sudden_t >= bb.shrink_t) {
            bb.shrink_t = bb.sudden_t + 0.25f;
            bool any = false;
            for (int k = BB_RINGS - 1; k >= 1 && !any; k--) any = pick_and_warn(k);
            if (!any && bb.ring[0].seg[0].state == SEG_SOLID) {
                bool busy = false;
                for (int k = 1; k < BB_RINGS; k++)
                    for (int s = 0; s < bb.ring[k].n; s++) busy |= bb.ring[k].seg[s].state == SEG_WOBBLE;
                if (!busy) bb.core_r = maxf(0.0f, bb.core_r - 0.55f * 0.25f);
            }
            // a ring raft has no core: once everything else is gone, end it
            if (!any && bb.ring[0].seg[0].state == SEG_GONE) bb.core_r = 0;
        }
    }
}

// ---------------------------------------------------------------- spawning

static bool spawn_taken(V3 at, int n) {
    for (int j = 0; j < n; j++)
        if (v3_dist(flat(bb.pl[j].pos), flat(at)) < BB_TUBE_R * 2 + 0.1f) return true;
    return false;
}

// i: how many are placed already
static V3 find_spawn(V3 want, int i) {
    if (bb_supported_safe(want.x, want.z) && bb_edge_dist(want, NULL) > 1.2f) return want;
    V3 best = want;
    float bd = -1;
    for (int k = 0; k < 48; k++) {
        float a = atan2f(want.z, want.x) + (k % 2 ? 1 : -1) * (k / 2) * 0.13f;
        for (float r = 1.0f; r <= 6.2f; r += 0.6f) {
            V3 p = v3(cosf(a) * r, BB_DECK_Y, sinf(a) * r);
            if (!bb_supported_safe(p.x, p.z) || spawn_taken(p, i)) continue;
            float e = bb_edge_dist(p, NULL) - 0.15f * fabsf(r - v3_len(flat(want)));
            if (e > bd) { bd = e; best = p; }
        }
        if (bd > 1.4f) break;
    }
    return best;
}

void bb_players_spawn(void) {
    static const float A2[2] = {180, 0}, A3[3] = {210, 330, 90}, A4[4] = {200, 340, 70, 270};
    const float* ang = bb.n <= 2 ? A2 : bb.n == 3 ? A3 : A4;
    for (int i = 0; i < bb.n; i++) {
        BbPlayer* p = &bb.pl[i];
        int wins = p->wins, kos = p->kos, saves = p->saves, counters = p->counters, powers = p->powers;
        float survive = p->survive;
        memset(p, 0, sizeof *p);
        p->wins = wins; p->kos = kos; p->saves = saves; p->survive = survive; p->counters = counters; p->powers = powers;
        float a = ang[i] * PI_F / 180.0f;
        V3 d = v3_add(v3_scale(bb.right, cosf(a)), v3_scale(bb.fwd, sinf(a)));
        p->pos = find_spawn(v3_add(v3_scale(d, 4.3f), v3(0, BB_DECK_Y, 0)), i);
        p->pos.y = BB_DECK_Y;
        V3 c = v3_norm(v3(-p->pos.x, 0, -p->pos.z));
        p->face = atan2f(c.x, c.z);
        p->state = PS_DECK;
        p->last_hitter = -1;
        p->out_at = -1;
        p->in.aim = p->pos;
        p->edge_d = bb_edge_dist(p->pos, &p->edge_away);
        pose_reset(&p->pose);
    }
}

int bb_on_deck_count(void) {
    int c = 0;
    for (int i = 0; i < bb.n; i++) c += bb.pl[i].state == PS_DECK;
    return c;
}

// ---------------------------------------------------------------- players

static float ke_of(const BbPlayer* p, float m) { V3 v = flat(p->vel); return 0.5f * m * v3_dot(v, v); }
// most energy a velocity kick dv can add to a body moving at v
static float kick_bound(const BbPlayer* p, float m, float dv) { return m * v3_len(flat(p->vel)) * dv + 0.5f * m * dv * dv; }

static float mass_of(const BbPlayer* p) {
    float m = 1.0f;
    if (p->brace) m = 2.6f;
    else if (p->dash_t > 0) m = 1.25f;
    if (p->stun > 0.2f) m *= 0.9f;
    return m;
}

static void start_fall(int i) {
    BbPlayer* p = &bb.pl[i];
    p->state = PS_FALL;
    p->fall_t = 0;
    if (bb.n > 2 && bb_on_deck_count() == 2) music_set_layer(0.8f);
    p->charging = false;
    p->brace = false;
    V3 h = flat(p->vel);
    V3 out = v3_norm(flat(p->pos));
    if (v3_len(p->lip_in) > 0.5f) out = v3_scale(p->lip_in, -1);
    if (v3_dot(h, out) < 1.8f) h = v3_add(h, v3_scale(out, 1.8f - v3_dot(h, out)));
    p->vel = v3(h.x, 3.2f, h.z);
    V3 dir = v3_norm(h);
    p->tumble_axis = v3_norm(v3(dir.z, 0, -dir.x));
    p->tumble = 0;
    p->tumble_v = 5.5f + v3_len(h) * 0.5f;
    p->out_at = bb.round_t;
    p->out_order = ++bb.falls_this_round;
    p->surprise_t = 1.0f;
    bb_sfx_at(SFX_FALL, 0.8f, rng_range(&bb.rng, 0.95f, 1.1f), p->pos);
    bb_sfx_at(SFX_VOICE_HUH, 0.8f, 1.1f * peb_voice(&bb.setup.peb[i]), p->pos);
    bb_rumble(i, 14);
    int hitter = (p->last_hitter >= 0 && p->last_hitter != i && p->last_hit_age < 3.0f) ? p->last_hitter : -1;
    if (hitter >= 0) {
        BbPlayer* k = &bb.pl[hitter];
        k->kos++;
        k->grin_t = 1.4f;
    }
}

static void splash_down(int i) {
    BbPlayer* p = &bb.pl[i];
    V3 at = v3(p->pos.x, 0.02f, p->pos.z);
    p->state = PS_UNDER;
    p->swim_t = 0;
    splash(at, 1.0f);
    bb_ping(at, rgba(255, 255, 255, 190), 2.6f, 1.1f);
    bb_sfx_at(SFX_SPLASH, 1.0f, rng_range(&bb.rng, 0.9f, 1.05f), at);
    bb.cam.shake = maxf(bb.cam.shake, 0.3f);
    bb.bob_v -= 0.6f;
    bb_callout(i, "OUT");
    bb.ev_splash = true;
    bb.cheer_t = 2.2f;
    float a = atan2f(p->pos.z, p->pos.x);
    float r = clampf(maxf(sqrtf(p->pos.x * p->pos.x + p->pos.z * p->pos.z), bb_outer_radius() + 1.3f), 0, BB_LANE_R - 0.8f);
    p->pos = v3(cosf(a) * r, SWIM_Y, sinf(a) * r);
    p->vel = v3(cosf(a) * 1.2f, 0, sinf(a) * 1.2f);
    for (int j = 0; j < bb.n; j++)
        if (j != i && bb.pl[j].state == PS_SWIM) bb.pl[j].surprise_t = 0.8f;
}

static void spin_bump(int i) {
    BbPlayer* p = &bb.pl[i];
    p->spin_cd = 1.6f;
    p->spin_t = 0.45f;
    p->spin = 30.0f * (rng_f(&bb.rng) < 0.5f ? -1 : 1);
    p->sq = -0.25f;
    bb_ping(p->pos, WHITE, 2.6f, 0.35f);
    bb_sfx_at(SFX_BOING, 0.7f, 1.3f, p->pos);
    for (int j = 0; j < bb.n; j++) {
        BbPlayer* o = &bb.pl[j];
        if (j == i || o->state != PS_DECK) continue;
        V3 d = flat(v3_sub(o->pos, p->pos));
        float dist = v3_len(d);
        if (dist > BB_TUBE_R * 2 + 0.75f || dist < 1e-4f) continue;
        V3 n = v3_scale(d, 1.0f / dist);
        // spin is the answer to a brace: it breaks the guard and shoves for real
        bool broke = o->brace;
        float k = broke ? 6.5f : 4.6f;
        o->vel = v3_add(o->vel, v3_scale(n, k));
        o->stun = maxf(o->stun, broke ? 0.55f : 0.25f);
        if (broke) {
            o->brace = false;
            o->winded = 0.9f;
            bb.ev_guard = true;
            bb_callout(i, "GUARD BREAK");
            bb_sfx_at(SFX_HIT, 0.8f, 1.2f, o->pos);
            bb.hitpause = 3;
        }
        o->surprise_t = 0.6f;
        o->spin += 14.0f;
        o->last_hitter = i;
        o->last_hit_age = 0;
        o->sq = 0.3f;
        o->kb_from = o->pos;
        o->kb_t = 0.01f;
        bb_rumble(j, broke ? 10 : 6);
        spray(v3_add(o->pos, v3(-n.x * 0.7f, 0.5f, -n.z * 0.7f)), broke ? 12 : 6, 4.0f, 0.13f);
    }
    bb_rumble(i, 4);
}

static void dash(int i) {
    BbPlayer* p = &bb.pl[i];
    V3 dir = flat(v3_sub(p->in.aim, p->pos));
    if (v3_len(dir) < 0.35f) dir = v3(sinf(p->face), 0, cosf(p->face));
    dir = v3_norm(dir);
    float c = p->charge;
    bool power = p->held_t >= BB_CHARGE_T && p->held_t <= BB_CHARGE_T + BB_POWER_WIN;
    float speed = (5.0f + 8.0f * c) * (power ? 1.12f : 1.0f);
    p->vel = v3_add(v3_scale(dir, speed), v3_scale(flat(p->vel), 0.2f));
    p->vel.y = 0;
    p->dash_t = 0.25f + 0.3f * c;
    p->dash_pow = (0.25f + 0.75f * c) * (power ? 1.25f : 1.0f);
    p->power = power;
    p->dash_hit = false;
    p->cooldown = 0.45f + 0.25f * c;
    p->charging = false;
    p->charge = 0;
    p->held_t = 0;
    p->face = atan2f(dir.x, dir.z);
    p->sq = 0.35f + 0.2f * c;
    p->grin_t = 0.8f;
    fx_burst(FX_PUFF, W(v3_add(p->pos, v3(-dir.x * 0.6f, 0.15f, -dir.z * 0.6f))), 4 + (int)(c * 5), 1.5f, rgba(255, 255, 255, 200), 0.42f);
    bb_sfx_at(SFX_DASH, 0.6f + 0.35f * c, 0.9f + 0.3f * c, p->pos);
    if (power) {
        p->powers++;
        p->flash_t = 0.3f;
        bb.ev_power = true;
        bb_sfx_at(SFX_BOOST, 0.8f, 1.1f, p->pos);
        bb_ping(p->pos, rgb(150, 230, 255), 2.2f, 0.3f);
    }
    bb_rumble(i, 3 + (int)(c * 4) + (power ? 4 : 0));
}

static void handle_input(int i, float dt, bool live) {
    BbPlayer* p = &bb.pl[i];
    BbInput in = p->in;
    if (!live) {
        // the whistle ends a charge or a dash, it does not let one fly
        p->charging = p->brace = false;
        p->charge = p->held_t = p->dash_t = 0;
        return;
    }
    bool stunned = p->stun > 0.25f;

    if (in.b && p->brace_cd <= 0 && p->winded <= 0 && p->dash_t <= 0 && !stunned) {
        if (!p->brace) {
            p->brace = true;
            p->brace_t = 0;
            p->sq = -0.3f;
            bb_sfx_at(SFX_STEP, 0.6f, 0.8f, p->pos);
        }
        p->brace_t += dt;
        // holding a brace forever tires you out
        if (p->brace_t > 1.8f) { p->brace = false; p->winded = 1.0f; }
    } else if (p->brace) {
        p->brace = false;
        p->brace_cd = 0.35f;
    }

    if (p->brace) {
        p->brace_seen = bb.time;
        p->charging = false;
        p->charge = 0;
        p->held_t = 0;
    } else if (p->charging) {
        float before = p->held_t;
        p->held_t += dt;
        if (p->held_t <= BB_CHARGE_T) {
            p->charge = p->held_t / BB_CHARGE_T;
        } else if (p->held_t > BB_CHARGE_T + BB_POWER_WIN) {
            // held past the window: the charge sags and has to be released or rebuilt
            p->charge = maxf(0.7f, p->charge - dt * 1.2f);
        } else {
            p->charge = 1;
        }
        if (before < BB_CHARGE_T && p->held_t >= BB_CHARGE_T) bb_sfx_at(SFX_SPARKLE, 0.55f, 1.25f, p->pos);
        if (!in.a) dash(i);
    } else if (in.a && p->cooldown <= 0 && p->dash_t <= 0 && !stunned && p->lip_t <= 0) {
        p->charging = true;
        p->charge = 0;
        p->held_t = 0;
    }
    if (in.shake && p->spin_cd <= 0 && !stunned && !p->charging) spin_bump(i);
}

static void steer(int i, float dt, bool live) {
    BbPlayer* p = &bb.pl[i];
    V3 to = flat(v3_sub(live ? p->in.aim : p->pos, p->pos));
    float d = v3_len(to);
    float vmax = 4.8f, amax = 13.0f;
    if (p->charging) { vmax = 2.2f; amax = 8.0f; }
    if (p->brace) { vmax = 1.1f; amax = 6.0f; }
    if (p->dash_t > 0) amax = 1.6f;
    if (p->stun > 0) amax *= 0.15f;
    if (p->winded > 0) vmax *= 0.6f;
    if (!live) { vmax = 0; amax = 9.0f; }
    V3 vdes = d > 0.22f ? v3_scale(to, minf(vmax, (d - 0.2f) * 3.2f) / d) : v3(0, 0, 0);
    V3 acc = clamp_len(v3_scale(v3_sub(vdes, flat(p->vel)), 7.0f), amax);
    p->vel = v3_add(p->vel, v3_scale(acc, dt));
    float drag = p->stun > 0 ? STUN_DRAG : (p->dash_t > 0 ? 1.7f : 0.9f);
    p->vel = v3_scale(p->vel, expf(-drag * dt));
    p->vel.y = 0;
}

static void edge_check(int i, float dt, bool live) {
    BbPlayer* p = &bb.pl[i];
    if (bb_supported(p->pos.x, p->pos.z)) {
        if (p->lip_t > 0.12f && live) {
            p->saves++;
            p->phew_t = 1.2f;
            bb.ev_save = true;
            bb_callout(i, "SAVE");
            bb_sfx_at(SFX_SPARKLE, 0.7f, 0.9f, p->pos);
        }
        p->lip_t = 0;
        p->lip_peak = 0;
        p->lip_in = v3(0, 0, 0);
        return;
    }
    if (!live) {
        // round already decided: nobody falls during the celebration, they step back onto planks
        V3 best = v3(-p->pos.x, 0, -p->pos.z);
        float bd = 1e9f;
        for (int d = 0; d < 16; d++) {
            float a = d * TAU_F / 16;
            for (float s = 0.2f; s <= 3.0f; s += 0.2f) {
                float x = p->pos.x + cosf(a) * s, z = p->pos.z + sinf(a) * s;
                if (bb_supported(x, z)) { if (s < bd) { bd = s; best = v3(cosf(a), 0, sinf(a)); } break; }
            }
        }
        p->pos = v3_add(p->pos, v3_scale(v3_norm(best), minf(bd < 1e8f ? bd + 0.05f : 0.1f, 4.0f * dt)));
        p->vel = v3_scale(p->vel, 0.8f);
        return;
    }
    V3 sum = v3(0, 0, 0);
    int near = 0, far = 0;
    for (int d = 0; d < 12; d++) {
        float a = d * TAU_F / 12;
        V3 o = v3(cosf(a), 0, sinf(a));
        if (bb_supported(p->pos.x + o.x * BB_LIP * 0.5f, p->pos.z + o.z * BB_LIP * 0.5f)) { sum = v3_add(sum, o); near++; }
        else if (bb_supported(p->pos.x + o.x * BB_LIP, p->pos.z + o.z * BB_LIP)) { sum = v3_add(sum, v3_scale(o, 0.6f)); far++; }
    }
    if (!near && !far) { start_fall(i); return; }
    V3 in = v3_norm(sum);
    float vout = -v3_dot(flat(p->vel), in);
    if (vout > 3.4f && p->lip_t <= 0) { p->lip_in = in; start_fall(i); return; }
    if (p->lip_t <= 0) {
        bb_sfx_at(SFX_VOICE_HUH, 0.7f, 1.25f * peb_voice(&bb.setup.peb[i]), p->pos);
        p->surprise_t = 0.6f;
        bb_rumble(i, 5);
    }
    p->lip_in = in;
    p->lip_t += dt;
    p->lip_peak = maxf(p->lip_peak, near ? 0.5f : 1.0f);
    if (vout > 0) p->vel = v3_add(p->vel, v3_scale(in, vout * (1 - expf(-9 * dt))));
    p->vel = v3_sub(p->vel, v3_scale(in, (near ? 1.6f : 3.2f) * dt));
    if (p->lip_t > 0.9f) start_fall(i);
}

static void bonk_feedback(int ia, int ib, V3 at, V3 n, float power, bool clash, bool blocked, bool counter) {
    BbPlayer *a = &bb.pl[ia], *b = &bb.pl[ib];
    V3 fx_at = v3_add(at, v3(0, 0.55f, 0));
    if (power > 2.2f && !bb.ev_first_bonk) bb.ev_first_bonk = true;
    bb.bonks++;
    float x = saturate((power - 1.5f) / 9.0f);
    bb_sfx_at(SFX_BUMP, 0.35f + 0.6f * x, 1.15f - 0.3f * x + rng_range(&bb.rng, -0.05f, 0.05f), at);
    bb.tilt_v = v3_add(bb.tilt_v, v3_scale(n, 0.012f * power));
    bool rich = bb.fx_bonks++ < 2;
    if (power < 2.2f) {
        if (rich) fx_burst(FX_PUFF, W(fx_at), 2, 1.0f, rgba(255, 255, 255, 150), 0.3f);
        return;
    }
    if (rich) {
        spray(fx_at, 6 + (int)(x * 14), 3.0f + 3.0f * x, 0.12f + 0.05f * x);
        fx_burst(FX_PUFF, W(fx_at), 2 + (int)(x * 4), 1.5f + 2.0f * x, rgba(255, 255, 255, 150), 0.35f + 0.25f * x);
    }
    bb_rumble(ia, 4 + (int)(x * 10));
    bb_rumble(ib, 4 + (int)(x * 10));
    bb.cam.shake = maxf(bb.cam.shake, 0.08f + 0.28f * x);
    if (counter) {
        bb.hitpause = 5;
        bb.cam.punch = 1.0f;
        bb.cam.punch_at = at;
        bb_callout(a->brace && a->brace_t <= BB_PARRY_WIN ? ia : ib, "COUNTER");
        bb_sfx_at(SFX_HIT, 1.0f, 0.85f, at);
        bb_ping(at, rgb(150, 230, 255), 3.2f, 0.4f);
        return;
    }
    if (blocked) {
        bb_callout(a->brace ? ia : ib, "BLOCK");
        bb_sfx_at(SFX_BOING, 0.7f, 0.75f, at);
        return;
    }
    if (power > 6.5f) {
        bb.hitpause = power > 9.5f ? 5 : 3;
        bb.cam.punch = maxf(bb.cam.punch, 0.5f + 0.5f * x);
        bb.cam.punch_at = at;
        bb_sfx_at(SFX_HIT, 0.9f, 1.0f, at);
        bb_ping(at, WHITE, 2.8f, 0.35f);
        bool a_hits = a->dash_t > b->dash_t;
        if (clash) bb_callout(ia, "CLASH"), bb_callout(ib, "CLASH");
        else if (a_hits ? a->power : b->dash_t > 0 && b->power) bb_callout(a_hits ? ia : ib, "POWER HIT");
        BbPlayer* victim = a_hits ? b : a;
        bb_sfx_at(SFX_VOICE_OOF, 0.8f, rng_range(&bb.rng, 0.95f, 1.1f) * peb_voice(&bb.setup.peb[a_hits ? ib : ia]), victim->pos);
    }
}

static void collide(int ia, int ib) {
    BbPlayer *a = &bb.pl[ia], *b = &bb.pl[ib];
    V3 d = flat(v3_sub(b->pos, a->pos));
    float dist = v3_len(d), min_d = BB_TUBE_R * 2;
    if (dist >= min_d) return;
    V3 n = dist > 1e-5f ? v3_scale(d, 1.0f / dist) : v3(1, 0, 0);
    float ma = mass_of(a), mb = mass_of(b);
    float pen = min_d - dist;
    a->pos = v3_sub(a->pos, v3_scale(n, pen * mb / (ma + mb)));
    b->pos = v3_add(b->pos, v3_scale(n, pen * ma / (ma + mb)));
    V3 rv = v3_sub(a->vel, b->vel);
    float vrel = v3_dot(rv, n);
    if (vrel <= 0) return;
    V3 t = v3(-n.z, 0, n.x);
    float vt = v3_dot(rv, t);
    bool a_dash = a->dash_t > 0, b_dash = b->dash_t > 0;
    // a brace that lands just before the hit turns the dash around: the counter
    bool a_counter = a->brace && a->brace_t <= BB_PARRY_WIN && b_dash && vrel > 3.0f;
    bool b_counter = b->brace && b->brace_t <= BB_PARRY_WIN && a_dash && vrel > 3.0f;
    bb.n_collisions++;
    if (b_counter || a_counter) {
        BbPlayer *def = b_counter ? b : a, *att = b_counter ? a : b;
        V3 nn = b_counter ? n : v3_scale(n, -1);
        float sp = v3_dot(att->vel, nn);
        float ke0 = ke_of(a, ma) + ke_of(b, mb), bound = kick_bound(att, ma > mb ? ma : mb, fabsf(sp * 1.6f) + 3.5f);
        att->vel = v3_sub(att->vel, v3_scale(nn, sp * 1.6f + 3.5f));
        if (test_active()) {
            float gain = ke_of(a, ma) + ke_of(b, mb) - ke0;
            bb.energy_checks++;
            bb.max_gain = maxf(bb.max_gain, gain);
            if (gain > bound + 0.05f) { bb.energy_viol++; test_expect(false, "counter added %.2f energy (bound %.2f)", gain, bound); }
        }
        att->stun = 0.7f;
        att->dash_t = 0;
        att->surprise_t = 0.9f;
        att->last_hitter = b_counter ? ib : ia;
        att->last_hit_age = 0;
        att->kb_from = att->pos;
        att->kb_t = 0.01f;
        att->sq = -0.35f;
        def->vel = v3_scale(def->vel, 0.3f);
        def->counters++;
        def->grin_t = 1.0f;
        def->sq = 0.3f;
        bb.ev_counter = true;
        V3 at = v3_add(a->pos, v3_scale(n, BB_TUBE_R));
        bonk_feedback(ia, ib, at, n, 9, false, false, true);
        return;
    }
    float ke0 = ke_of(a, ma) + ke_of(b, mb);
    float j = (1 + RESTITUTION) * vrel / (1 / ma + 1 / mb);
    a->vel = v3_sub(a->vel, v3_scale(n, j / ma));
    b->vel = v3_add(b->vel, v3_scale(n, j / mb));
    // a plain bump never creates energy: restitution < 1
    float ke1 = ke_of(a, ma) + ke_of(b, mb);
    if (test_active()) {
        bb.energy_checks++;
        if (ke1 > ke0 * 1.0001f + 1e-3f) { bb.energy_viol++; test_expect(false, "bump created energy %.3f -> %.3f", ke0, ke1); }
    }
    float bonus_b = a_dash ? DASH_BONUS * a->dash_pow * (b->brace ? 0.3f : 1) : 0;
    float bonus_a = b_dash ? DASH_BONUS * b->dash_pow * (a->brace ? 0.3f : 1) : 0;
    float rb_a = (b->brace && a_dash) ? 1.5f + 2.0f * a->dash_pow : 0;
    float rb_b = (a->brace && b_dash) ? 1.5f + 2.0f * b->dash_pow : 0;
    float bound = kick_bound(a, ma, bonus_a + rb_a) + kick_bound(b, mb, bonus_b + rb_b);
    b->vel = v3_add(b->vel, v3_scale(n, bonus_b));
    a->vel = v3_sub(a->vel, v3_scale(n, bonus_a));
    bool blocked = rb_a > 0 || rb_b > 0;
    a->vel = v3_sub(a->vel, v3_scale(n, rb_a));
    b->vel = v3_add(b->vel, v3_scale(n, rb_b));
    // glancing hits trade tangential speed (a mass-weighted, purely dissipative impulse) and spin the tubes
    float ft = clampf(vt * 0.12f, -1.2f, 1.2f);
    a->vel = v3_sub(a->vel, v3_scale(t, ft * mb / (ma + mb)));
    b->vel = v3_add(b->vel, v3_scale(t, ft * ma / (ma + mb)));
    if (test_active()) {
        float gain = ke_of(a, ma) + ke_of(b, mb) - ke1;
        bb.energy_checks++;
        bb.max_gain = maxf(bb.max_gain, gain);
        if (gain > bound + 0.05f) { bb.energy_viol++; test_expect(false, "dash kick added %.2f energy (bound %.2f)", gain, bound); }
    }
    a->spin += vt * 2.2f;
    b->spin += vt * 2.2f;
    if (a_dash) { a->dash_t = minf(a->dash_t, 0.06f); a->dash_hit = true; }
    if (b_dash) { b->dash_t = minf(b->dash_t, 0.06f); b->dash_hit = true; }

    float dva = j / ma + bonus_a, dvb = j / mb + bonus_b;
    if (dvb > 2.5f) {
        b->stun = maxf(b->stun, clampf(dvb * STUN_PER_DV, 0.12f, 0.75f) * (b->brace ? 0.3f : 1));
        b->surprise_t = 0.7f;
        b->last_hitter = ia;
        b->last_hit_age = 0;
        b->kb_from = b->pos;
        b->kb_t = 0.01f;
    }
    if (dva > 2.5f) {
        a->stun = maxf(a->stun, clampf(dva * STUN_PER_DV, 0.12f, 0.75f) * (a->brace ? 0.3f : 1));
        a->surprise_t = 0.7f;
        a->last_hitter = ib;
        a->last_hit_age = 0;
        a->kb_from = a->pos;
        a->kb_t = 0.01f;
    }
    a->sq = -0.3f * saturate(dva / 6);
    b->sq = -0.3f * saturate(dvb / 6);
    V3 at = v3_add(a->pos, v3_scale(n, BB_TUBE_R));
    bonk_feedback(ia, ib, at, n, maxf(dva, dvb), a_dash && b_dash, blocked, false);
}

static void collide_ball(int i) {
    BbBall* bl = &bb.ball;
    BbPlayer* p = &bb.pl[i];
    if (bl->state != 2 || bl->pos.y > BB_DECK_Y + 1.0f) return;
    V3 d = flat(v3_sub(bl->pos, p->pos));
    float dist = v3_len(d), min_d = BB_TUBE_R + BALL_R;
    if (dist >= min_d) return;
    V3 n = dist > 1e-5f ? v3_scale(d, 1.0f / dist) : v3(1, 0, 0);
    const float mball = 0.45f;
    float mp = mass_of(p);
    float pen = min_d - dist;
    bl->pos = v3_add(bl->pos, v3_scale(n, pen * mp / (mp + mball)));
    p->pos = v3_sub(p->pos, v3_scale(n, pen * mball / (mp + mball)));
    float vrel = v3_dot(v3_sub(p->vel, bl->vel), n);
    if (vrel <= 0) return;
    float j = (1 + 1.25f) * vrel / (1 / mp + 1 / mball);
    p->vel = v3_sub(p->vel, v3_scale(n, j / mp));
    bl->vel = v3_add(bl->vel, v3_scale(n, j / mball));
    if (v3_len(flat(bl->vel)) < 5.0f) bl->vel = v3_add(flat(bl->vel), v3_scale(n, 5.0f - v3_len(flat(bl->vel))));
    bl->vy = maxf(bl->vy, 3.5f);
    bl->sq = 0.35f;
    float dv = j / mp;
    if (dv > 2.0f) {
        p->stun = maxf(p->stun, p->brace ? 0.05f : 0.25f);
        p->surprise_t = 0.6f;
    }
    p->sq = -0.2f;
    bb_sfx_at(SFX_BOING, 0.7f, 1.1f + rng_range(&bb.rng, -0.1f, 0.1f), bl->pos);
    spray(v3_add(p->pos, v3_add(v3_scale(n, BB_TUBE_R), v3(0, 0.4f, 0))), 6, 3.0f, 0.12f);
    bb_rumble(i, 5);
}

static void update_deck_player(int i, float dt, bool live) {
    BbPlayer* p = &bb.pl[i];
    if (live) p->survive += dt;
    // skid trail while a dash is still carrying speed
    if (p->dash_t > 0 && rng_f(&bb.rng) < 0.22f) {
        V3 back = v3_scale(v3_norm(flat(p->vel)), -BB_TUBE_R);
        fx_spawn(FX_PUFF, W(v3_add(p->pos, v3(back.x, 0.12f, back.z))), v3(0, 0.4f, 0), rgba(255, 255, 255, p->power ? 220 : 150),
                 p->power ? 0.42f : 0.3f, 0.35f);
    }
    steer(i, dt, live);
    if (bb.wave.state == 1) {
        float k = 1 - fabsf(bb_wave_crest()) / 8.0f;
        if (k > 0) p->vel = v3_add(p->vel, v3_scale(bb.wave.dir, 8.5f * k * (p->brace ? 0.35f : 1) * dt));
    }
    float sp = v3_len(p->vel);
    if (sp > 22.0f) p->vel = v3_scale(p->vel, 22.0f / sp);
    V3 to = v3_add(p->pos, v3_scale(p->vel, dt));
    // once the round is decided the edge holds: whoever is left skids to a stop on it
    if (!live && bb_supported(p->pos.x, p->pos.z) && !bb_supported(to.x, to.z)) p->vel = v3_scale(p->vel, -0.2f);
    else p->pos = to;
    p->pos.y = BB_DECK_Y;
}

static void update_air_water(int i, float dt) {
    BbPlayer* p = &bb.pl[i];
    if (p->state == PS_FALL) {
        p->fall_t += dt;
        p->vel.y -= 22.0f * dt;
        p->vel.x *= expf(-0.6f * dt);
        p->vel.z *= expf(-0.6f * dt);
        p->pos = v3_add(p->pos, v3_scale(p->vel, dt));
        p->tumble += p->tumble_v * dt;
        if (p->pos.y < -0.25f) splash_down(i);
    } else if (p->state == PS_UNDER) {
        p->swim_t += dt;
        if (rng_f(&bb.rng) < 0.15f)
            fx_spawn(FX_PUFF, W(v3(p->pos.x + rng_range(&bb.rng, -0.3f, 0.3f), 0.05f, p->pos.z + rng_range(&bb.rng, -0.3f, 0.3f))),
                     v3(0, 0.6f, 0), rgba(240, 250, 255, 190), 0.25f, 0.5f);
        if (p->swim_t > 0.5f) {
            p->state = PS_SWIM;
            p->swim_t = 0;
            p->sq = 0.45f;
            splash(p->pos, 0.35f);
            bb_sfx_at(SFX_POP, 0.5f, 0.9f, p->pos);
        }
    } else if (p->state == PS_SWIM) {
        p->swim_t += dt;
        float r_min = bb_outer_radius() + 1.25f;
        V3 to = flat(v3_sub(p->in.aim, p->pos));
        float d = v3_len(to);
        V3 want = d > 0.4f ? v3_scale(to, minf(1.4f, d) / d) : v3(0, 0, 0);
        p->vel = v3_add(p->vel, v3_scale(v3_sub(want, flat(p->vel)), 2.0f * dt));
        // the score chips hide the water in front of the raft: a current carries swimmers round to the side
        float ahead = v3_dot(p->pos, bb.fwd), side = v3_dot(p->pos, bb.right);
        if (ahead < 0.6f - bb_outer_radius()) p->vel = v3_add(p->vel, v3_scale(v3_add(v3_scale(bb.right, side < 0 ? -1.0f : 1.0f), bb.fwd), 5.0f * dt));
        p->pos = v3_add(p->pos, v3_scale(flat(p->vel), dt));
        float r = sqrtf(p->pos.x * p->pos.x + p->pos.z * p->pos.z);
        float r_max = BB_LANE_R - 0.8f;
        if (r < r_min) p->pos = v3_scale(p->pos, r_min / maxf(r, 0.01f));
        if (r > r_max) p->pos = v3_scale(p->pos, r_max / r);
        p->pos.y = SWIM_Y + sinf(bb.time * 2.3f + i * 1.7f) * 0.05f;
        if (p->in.a && p->splash_cd <= 0) {
            p->splash_cd = 0.6f;
            V3 at = v3(p->pos.x, 0.1f, p->pos.z);
            V3 tr = v3_norm(flat(v3_scale(p->pos, -1)));
            for (int k = 0; k < 10; k++)
                fx_spawn(FX_SPLASH, W(at), v3(tr.x * rng_range(&bb.rng, 2, 4) + rng_range(&bb.rng, -1, 1), rng_range(&bb.rng, 3, 5),
                                              tr.z * rng_range(&bb.rng, 2, 4) + rng_range(&bb.rng, -1, 1)), SPLASH_C, 0.2f, 0.7f);
            bb_sfx_at(SFX_SPLASH, 0.35f, 1.5f, at);
            p->sq = 0.3f;
        }
        if (p->splash_cd > 0) p->splash_cd -= dt;
        if (rng_f(&bb.rng) < 0.02f) bb_ping(p->pos, rgba(255, 255, 255, 90), 1.6f, 1.2f);
    }
}

static void swimmers_separate(void) {
    for (int a = 0; a < bb.n; a++)
        for (int b = a + 1; b < bb.n; b++) {
            BbPlayer *p = &bb.pl[a], *q = &bb.pl[b];
            if (p->state != PS_SWIM || q->state != PS_SWIM) continue;
            V3 d = flat(v3_sub(q->pos, p->pos));
            float l = v3_len(d);
            if (l < 1.5f && l > 1e-4f) {
                V3 n = v3_scale(d, (1.5f - l) * 0.5f / l);
                p->pos = v3_sub(p->pos, n);
                q->pos = v3_add(q->pos, n);
            }
        }
}

static void update_timers(BbPlayer* p, float dt) {
    p->cooldown = maxf(0, p->cooldown - dt);
    if (p->dash_t > 0 && p->dash_t - dt <= 0 && !p->dash_hit) p->whiff_t = 0.6f;
    p->dash_t = maxf(0, p->dash_t - dt);
    p->whiff_t = maxf(0, p->whiff_t - dt);
    p->stun = maxf(0, p->stun - dt);
    p->spin_cd = maxf(0, p->spin_cd - dt);
    p->spin_t = maxf(0, p->spin_t - dt);
    p->brace_cd = maxf(0, p->brace_cd - dt);
    p->winded = maxf(0, p->winded - dt);
    p->surprise_t = maxf(0, p->surprise_t - dt);
    p->grin_t = maxf(0, p->grin_t - dt);
    p->phew_t = maxf(0, p->phew_t - dt);
    p->flash_t = maxf(0, p->flash_t - dt);
    p->last_hit_age += dt;
}

static void update_visuals(int i, float dt) {
    BbPlayer* p = &bb.pl[i];
    p->sq_v += (-p->sq * 220.0f - p->sq_v * 13.0f) * dt;
    p->sq += p->sq_v * dt;
    p->twist = wrap_pi(p->twist + p->spin * dt);
    p->spin *= expf(-2.2f * dt);
    // once the whirl dies down the rider comes round to face the way they are going
    if (fabsf(p->spin) < 4.0f) p->twist = approach_angle(p->twist, 0, 5.0f);
    V3 lean_target = v3(0, 0, 0);
    if (p->state == PS_DECK) {
        lean_target = clamp_len(v3_scale(p->acc_f, -0.022f), 0.45f);
        if (p->lip_t > 0) lean_target = v3_add(lean_target, v3_scale(p->lip_in, -0.25f - 0.12f * sinf(bb.time * 22)));
        if (p->charging) lean_target = v3_add(lean_target, v3_scale(v3(sinf(p->face), 0, cosf(p->face)), -0.12f * p->charge));
    }
    p->lean_v = v3_add(p->lean_v, v3_scale(v3_sub(v3_scale(v3_sub(lean_target, p->lean), 90.0f), v3_scale(p->lean_v, 9.0f)), dt));
    p->lean = v3_add(p->lean, v3_scale(p->lean_v, dt));

    V3 hv = flat(p->vel);
    float sp = v3_len(hv);
    if (p->state == PS_DECK) {
        if (p->charging) {
            V3 to = flat(v3_sub(p->in.aim, p->pos));
            if (v3_len(to) > 0.3f) p->face = approach_angle(p->face, atan2f(to.x, to.z), 14.0f);
        } else if (sp > 0.8f && p->stun <= 0.3f && p->spin_t <= 0) {
            p->face = approach_angle(p->face, atan2f(hv.x, hv.z), 9.0f);
        }
    } else if (p->state == PS_SWIM) {
        p->face = approach_angle(p->face, atan2f(-p->pos.x, -p->pos.z), 2.0f);
    }

    // seated all the time: the state shows in how the rider leans, what the hands do (bumper_draw.c) and the face
    PebPose* ps = &p->pose;
    PebFace face = FACE_AUTO;
    float lean = 0.12f, squash = 0;
    if (p->state == PS_DECK) {
        if (p->lip_t > 0) { face = FACE_SURPRISED; lean = -0.05f; }
        else if (p->stun > 0.45f) face = FACE_DIZZY;
        else if (p->brace) { face = FACE_DETERMINED; lean = 0.4f; squash = -0.12f; }
        else if (p->charging) { face = FACE_DETERMINED; lean = 0.12f - 0.22f * p->charge; squash = -0.12f * p->charge; }
        else if (p->dash_t > 0) { face = FACE_SHOUT; lean = 0.5f; }
        else lean = 0.12f + 0.04f * minf(sp, 5.0f);
        if (p->surprise_t > 0 && !p->brace) face = FACE_SURPRISED;
        else if (p->grin_t > 0 && p->dash_t <= 0) face = FACE_GRIN;
        else if (p->phew_t > 0) face = FACE_HAPPY;
    } else if (p->state == PS_FALL) {
        face = FACE_SHOUT;
    } else {
        face = p->surprise_t > 0 ? FACE_SURPRISED : FACE_SAD;
        lean = 0;
    }
    if (i == bb.cele_slot && p->state == PS_DECK) {
        face = FACE_HAPPY;
        lean = 0.05f;
        // winners play to the camera
        V3 eye = v3_sub(bb.cam.cam.eye, bb.C);
        p->face = approach_angle(p->face, atan2f(eye.x - p->pos.x, eye.z - p->pos.z), 5.0f);
    }
    ps->anim = PEB_SIT;
    ps->t += dt;
    ps->speed = 0;
    ps->face = face;
    ps->lean = approach(ps->lean, lean, 12.0f);
    ps->squash = squash + p->sq * 0.4f;
}

static void measure_knockback(BbPlayer* p, float dt) {
    if (p->kb_t <= 0) return;
    p->kb_t += dt;
    if (p->state != PS_DECK || (p->stun <= 0 && v3_len(flat(p->vel)) < 1.0f) || p->kb_t > 3) {
        float d = v3_dist_xz(p->pos, p->kb_from);
        if (p->state == PS_DECK) {
            bb.kb_n++;
            bb.kb_sum += d;
            bb.kb_max = maxf(bb.kb_max, d);
        }
        p->kb_t = 0;
    }
}

void bb_sim_step(float dt, bool live) {
    const int SUB = 2;
    float h = dt / SUB;
    V3 prev_v[MAX_PLAYERS];
    for (int i = 0; i < bb.n; i++) prev_v[i] = bb.pl[i].vel;
    for (int i = 0; i < bb.n; i++)
        if (bb.pl[i].state == PS_DECK) handle_input(i, dt, live);
    for (int sub = 0; sub < SUB; sub++) {
        for (int i = 0; i < bb.n; i++)
            if (bb.pl[i].state == PS_DECK) update_deck_player(i, h, live);
        for (int a = 0; a < bb.n; a++)
            for (int b = a + 1; b < bb.n; b++)
                if (bb.pl[a].state == PS_DECK && bb.pl[b].state == PS_DECK) collide(a, b);
        for (int i = 0; i < bb.n; i++)
            if (bb.pl[i].state == PS_DECK) collide_ball(i);
        // pile-ups: a couple of position-only passes so four tubes into one point still separate
        for (int it = 0; it < 2; it++)
            for (int a = 0; a < bb.n; a++)
                for (int b = a + 1; b < bb.n; b++) {
                    BbPlayer *p = &bb.pl[a], *q = &bb.pl[b];
                    if (p->state != PS_DECK || q->state != PS_DECK) continue;
                    V3 d = flat(v3_sub(q->pos, p->pos));
                    float dist = v3_len(d), min_d = BB_TUBE_R * 2;
                    if (dist >= min_d) continue;
                    V3 nn = dist > 1e-5f ? v3_scale(d, 1.0f / dist) : v3(1, 0, 0);
                    float mp = mass_of(p), mq = mass_of(q), pen = min_d - dist;
                    p->pos = v3_sub(p->pos, v3_scale(nn, pen * mq / (mp + mq)));
                    q->pos = v3_add(q->pos, v3_scale(nn, pen * mp / (mp + mq)));
                }
    }
    bb.edge_rr++;
    for (int i = 0; i < bb.n; i++) {
        BbPlayer* p = &bb.pl[i];
        if (p->state == PS_DECK) {
            edge_check(i, dt, live);
            // edge distance is a few hundred support lookups: refresh it round-robin
            if ((bb.edge_rr + i) % 2 == 0 || p->lip_t > 0) p->edge_d = bb_edge_dist(p->pos, &p->edge_away);
        } else {
            update_air_water(i, dt);
        }
        update_timers(p, dt);
        if (dt > 0) {
            V3 acc = v3_scale(v3_sub(flat(p->vel), flat(prev_v[i])), 1.0f / dt);
            p->acc_f = v3_lerp(p->acc_f, clamp_len(acc, 60.0f), 0.35f);
        }
        update_visuals(i, dt);
        measure_knockback(p, dt);
        float sp = v3_len(flat(p->vel));
        if (sp > bb.max_speed_seen) bb.max_speed_seen = sp;
    }
    swimmers_separate();
}

// ---------------------------------------------------------------- hazards

static void ball_start(void) {
    BbBall* b = &bb.ball;
    memset(b, 0, sizeof *b);
    b->state = 1;
    V3 p = v3(0, 0, 0);
    for (int k = 0; k < 12; k++) {
        float a = rng_range(&bb.rng, 0, TAU_F), r = rng_range(&bb.rng, 0.5f, 3.2f);
        p = v3(cosf(a) * r, 0, sinf(a) * r);
        if (bb_supported_safe(p.x, p.z)) break;
    }
    b->pos = v3(p.x, BB_DECK_Y + 16.0f, p.z);
    mtx_identity(b->rot);
    bb.ev_ball = true;
    bb_sfx_at(SFX_FALL, 0.7f, 1.3f, v3(b->pos.x, BB_DECK_Y, b->pos.z));
}

float bb_wave_crest(void) { return -34.0f + 13.0f * bb.wave.t; }

static void wave_start(void) {
    BbWave* w = &bb.wave;
    w->state = 1;
    w->t = 0;
    w->hit = false;
    float side = rng_f(&bb.rng) < 0.5f ? -1.0f : 1.0f;
    float tw = rng_range(&bb.rng, -0.45f, 0.45f);
    V3 r = v3_scale(bb.right, side);
    w->dir = v3_norm(v3_add(v3_scale(r, cosf(tw)), v3_scale(bb.fwd, sinf(tw))));
    bb.ev_wave = true;
    sfx_play(SFX_WIND, 0.7f, 0.8f, side * 0.6f);
}

static void update_ball(float dt) {
    BbBall* b = &bb.ball;
    if (!b->state) return;
    b->t += dt;
    b->sq *= expf(-8 * dt);
    if (b->state == 1) {
        b->vy -= 26.0f * dt;
        b->pos.y += b->vy * dt;
        if (b->pos.y <= BB_DECK_Y) {
            b->pos.y = BB_DECK_Y;
            b->state = 2;
            b->life = 0;
            b->vy = 7.0f;
            float a = rng_range(&bb.rng, 0, TAU_F);
            b->vel = v3(cosf(a) * 3.0f, 0, sinf(a) * 3.0f);
            b->sq = 0.5f;
            bb_sfx_at(SFX_BOING, 1.0f, 0.8f, b->pos);
            fx_burst(FX_PUFF, W(b->pos), 6, 2.5f, rgba(255, 255, 255, 190), 0.5f);
            bb_ping(b->pos, WHITE, 3.0f, 0.5f);
            bb.cam.shake = maxf(bb.cam.shake, 0.15f);
            bb.tilt_v = v3_add(bb.tilt_v, v3_scale(v3_norm(flat(b->pos)), 0.08f));
            for (int i = 0; i < bb.n; i++) {
                BbPlayer* p = &bb.pl[i];
                if (p->state != PS_DECK) continue;
                V3 d = flat(v3_sub(p->pos, b->pos));
                float l = v3_len(d);
                if (l < BALL_R + BB_TUBE_R + 0.3f) {
                    V3 n = l > 1e-4f ? v3_scale(d, 1 / l) : v3(1, 0, 0);
                    p->vel = v3_add(p->vel, v3_scale(n, p->brace ? 2.0f : 5.0f));
                    p->stun = maxf(p->stun, 0.4f);
                    p->surprise_t = 0.8f;
                    p->sq = -0.4f;
                }
            }
        }
        return;
    }
    if (b->state == 2) {
        b->life += dt;
        b->vel = v3_scale(b->vel, expf(-0.25f * dt));
        if (bb.wave.state == 1) {
            float k = 1 - fabsf(bb_wave_crest()) / 8.0f;
            if (k > 0) b->vel = v3_add(b->vel, v3_scale(bb.wave.dir, 10.0f * k * dt));
        }
        b->pos.x += b->vel.x * dt;
        b->pos.z += b->vel.z * dt;
        b->vy -= 20.0f * dt;
        b->pos.y += b->vy * dt;
        bool sup = bb_supported(b->pos.x, b->pos.z);
        if (sup && b->pos.y <= BB_DECK_Y) {
            b->pos.y = BB_DECK_Y;
            if (b->vy < -1.6f) {
                b->vy = -b->vy * 0.7f;
                b->sq = minf(0.4f, b->vy * 0.04f + 0.1f);
                bb_sfx_at(SFX_BOING, 0.35f, 1.4f, b->pos);
            } else {
                b->vy = 0;
            }
        }
        if (!sup && b->pos.y < BB_DECK_Y - 0.3f) {
            b->state = 3;
            b->t = 0;
            splash(b->pos, 0.7f);
            bb_sfx_at(SFX_SPLASH, 0.6f, 1.3f, b->pos);
        }
        V3 hv = flat(b->vel);
        float sp = v3_len(hv);
        if (sp > 0.05f) {
            V3 ax = v3_norm(v3(hv.z, 0, -hv.x));
            Mtx r, out;
            guMtxRotAxisRad(r, &ax, sp * dt / BALL_R);
            guMtxConcat(r, b->rot, out);
            guMtxCopy(out, b->rot);
        }
        if (b->life > 12.0f) {
            fx_burst(FX_PUFF, W(v3_add(b->pos, v3(0, BALL_R, 0))), 8, 3.0f, rgba(255, 255, 255, 210), 0.6f);
            bb_sfx_at(SFX_POP, 1.0f, 1.0f, b->pos);
            b->state = 0;
        }
        return;
    }
    if (b->state == 3) {
        b->vy = 0;
        b->pos.y = approach(b->pos.y, -0.35f + sinf(bb.time * 2) * 0.05f, 6);
        V3 out = v3_norm(flat(b->pos));
        b->vel = v3_lerp(b->vel, v3_scale(out, 1.4f), 0.02f);
        b->pos.x += b->vel.x * dt;
        b->pos.z += b->vel.z * dt;
        if (b->t > 6.0f || v3_len(flat(b->pos)) > BB_LANE_R + 2) b->state = 0;
    }
}

static void update_wave(float dt) {
    BbWave* w = &bb.wave;
    if (!w->state) return;
    float s0 = bb_wave_crest();
    w->t += dt;
    float s = bb_wave_crest();
    float g = s / 4.0f;
    bb.bob_v += 2.2f * (-2 * g * expf(-g * g)) * 13.0f / 4.0f * dt;
    bb.tilt_v = v3_add(bb.tilt_v, v3_scale(w->dir, 0.5f * expf(-g * g) * dt * (s < 0 ? 1 : -0.6f)));
    if (s0 < -7.0f && s >= -7.0f) {
        w->hit = true;
        bb.cam.shake = maxf(bb.cam.shake, 0.25f);
        sfx_play(SFX_SPLASH, 0.9f, 0.7f, 0);
        for (int k = 0; k < 26; k++) {
            float a = rng_range(&bb.rng, -1.1f, 1.1f);
            V3 base = v3_scale(w->dir, -bb_outer_radius());
            V3 side = v3(-w->dir.z, 0, w->dir.x);
            V3 at = v3_add(base, v3_scale(side, sinf(a) * bb_outer_radius()));
            fx_spawn(FX_SPLASH, W(v3(at.x, BB_DECK_Y, at.z)),
                     v3(w->dir.x * rng_range(&bb.rng, 2, 5), rng_range(&bb.rng, 4, 7.5f), w->dir.z * rng_range(&bb.rng, 2, 5)),
                     SPLASH_C, rng_range(&bb.rng, 0.2f, 0.34f), rng_range(&bb.rng, 0.6f, 1.0f));
        }
    }
    if (w->t > 0.3f && s < 33.0f && rng_f(&bb.rng) < 0.3f) {
        V3 side = v3(-w->dir.z, 0, w->dir.x), at = v3_add(v3_scale(w->dir, s + 0.3f), v3_scale(side, rng_range(&bb.rng, -16, 16)));
        fx_spawn(FX_SPLASH, W(v3(at.x, 1.1f, at.z)), v3(w->dir.x * 3, 2.5f, w->dir.z * 3), rgb(240, 250, 255), 0.25f, 0.5f);
    }
    if (s > 36.0f) w->state = 0;
}

void bb_hazards_update(float dt, bool live) {
    if (live && !bb.sudden) {
        if (bb.ball_every > 0 && bb.round_t >= bb.next_ball && !bb.ball.state) {
            ball_start();
            bb.next_ball = bb.round_t + bb.ball_every * rng_range(&bb.rng, 0.85f, 1.2f);
        }
        if (bb.wave_every > 0 && bb.round_t >= bb.next_wave && !bb.wave.state) {
            wave_start();
            bb.next_wave = bb.round_t + bb.wave_every * rng_range(&bb.rng, 0.85f, 1.2f);
        }
    }
    update_ball(dt);
    update_wave(dt);

    V3 w = v3(0, 0, 0);
    for (int i = 0; i < bb.n; i++)
        if (bb.pl[i].state == PS_DECK) w = v3_add(w, v3_scale(flat(bb.pl[i].pos), mass_of(&bb.pl[i]) * 0.004f));
    if (bb.ball.state == 2) w = v3_add(w, v3_scale(flat(bb.ball.pos), 0.003f));
    w = clamp_len(w, 0.045f);
    bb.tilt_v = v3_add(bb.tilt_v, v3_scale(v3_sub(v3_scale(v3_sub(w, bb.tilt), 26.0f), v3_scale(bb.tilt_v, 3.2f)), dt));
    bb.tilt = clamp_len(v3_add(bb.tilt, v3_scale(bb.tilt_v, dt)), 0.07f);
    bb.bob_v += (-bb.bob * 30.0f - bb.bob_v * 3.5f) * dt;
    bb.bob += bb.bob_v * dt;
}
