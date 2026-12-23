// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// flight: arcade glide physics, rings, drafting, cpu pilots and the autotest pointer bot
#include "glide_int.h"
#include "../../core/audio.h"
#include "../../core/fx.h"
#include "../../core/input.h"
#include "../../core/test.h"

#include <stdio.h>

#define PTR_DZ   0.07f
#define PTR_XR   0.25f    // full horizontal deflection, fraction of UI_W from center
#define PTR_YR   0.29f    // full vertical deflection, fraction of UI_H from center

// cpu skill sets precision and pace; style sets how a pilot races:
//   ace      threads lines cleanly and spends boost only on long straights
//   booster  sloppier lines, burns boost the moment there is some
//   drafter  tucks into rivals' slipstream and slingshots past
static const float SKILL_WOBBLE[3] = {4.8f, 3.5f, 2.0f};
static const float SKILL_REACT[3] = {3.6f, 5.5f, 8.5f};
static const float SKILL_CRUISE[3] = {0.76f, 0.81f, 0.90f};
static const float SKILL_EASE[3] = {1.0f, 1.0f, 0.5f};

GlAiParams gl_ai_params(int skill, int style) {
    skill = clampi(skill, 0, 2);
    GlAiParams p = {SKILL_WOBBLE[skill], SKILL_REACT[skill], SKILL_CRUISE[skill], 0.5f, 0.7f, 0.8f, style, SKILL_EASE[skill]};
    switch (style) {
        case STYLE_ACE: p.wobble *= 0.85f; p.boost_min = 0.4f; p.boost_greed = 0.8f; p.brake_k = 0.75f; break;
        case STYLE_BOOSTER: p.wobble *= 1.2f; p.boost_min = 0.25f; p.boost_greed = 1.0f; p.brake_k = 0.95f; break;
        case STYLE_DRAFTER: p.cruise *= 1.06f; p.boost_min = 0.5f; p.boost_greed = 0.9f; break;
    }
    if (skill == 0) p.boost_min = maxf(p.boost_min, 0.8f);
    return p;
}

// autotest stand-ins for a human: first-timer, decent, practiced. the decent one also flies for a lost remote
static const GlAiParams AI_BOT[3] = {
    {2.8f, 4.0f, 1.0f, 0.90f, 0.50f, 1.60f, STYLE_ACE},
    {1.5f, 6.0f, 1.0f, 0.45f, 0.85f, 0.80f, STYLE_ACE},
    {0.7f, 8.0f, 1.0f, 0.30f, 1.00f, 0.95f, STYLE_BOOSTER},
};
static const int BOT_LAG[3] = {7, 4, 3};          // frames between seeing and moving
static const float BOT_HAND[3] = {11.0f, 18.0f, 24.0f};   // how briskly the hand follows
static int bot_level(void) { return clampi(test_get_int("bot_skill", 1), 0, 2); }

V3 gl_racer_fwd(const GlRacer* r) {
    float cp = cosf(r->pitch);
    return v3(sinf(r->yaw) * cp, sinf(r->pitch), cosf(r->yaw) * cp);
}

// plain c matrix math: libogc's paired-single concat returned corrupted columns under
// dolphin mid-race, so glide builds its own transforms
void gl_mtx_mul(Mtx out, Mtx a, Mtx b) {
    Mtx t;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++)
            t[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + (j == 3 ? a[i][3] : 0.0f);
    memcpy(out, t, sizeof t);
}

// T * Ry * Rx * Rz, same convention as mtx_trs_euler
void gl_mtx_euler(Mtx out, V3 pos, V3 rot) {
    float cy = cosf(rot.y), sy = sinf(rot.y), cx = cosf(rot.x), sx = sinf(rot.x), cz = cosf(rot.z), sz = sinf(rot.z);
    out[0][0] = cy * cz + sy * sx * sz;  out[0][1] = -cy * sz + sy * sx * cz; out[0][2] = sy * cx;  out[0][3] = pos.x;
    out[1][0] = cx * sz;                 out[1][1] = cx * cz;                 out[1][2] = -sx;      out[1][3] = pos.y;
    out[2][0] = -sy * cz + cy * sx * sz; out[2][1] = sy * sz + cy * sx * cz;  out[2][2] = cy * cx;  out[2][3] = pos.z;
}

void gl_glider_mtx(const GlRacer* r, Mtx out) {
    float spd = saturate((r->speed - 16.0f) / 20.0f);
    float jitter = sinf(r->flutter * 23.0f) * 0.012f * spd + sinf(r->flutter * 9.0f) * 0.008f + sinf(r->flutter * 17.0f) * 0.3f * r->reel;
    gl_mtx_euler(out, r->pos, v3(-r->pitch, r->yaw, r->bank + jitter));
}

// the pilot lies in a harness under the keel and swings like a pendulum against pitch and bank
void gl_peb_mtx(const GlRacer* r, Mtx glider, Mtx out) {
    Mtx a, b, c;
    float lean = 0.55f + r->pitch * 0.4f + r->tuck * 0.14f;
    gl_mtx_euler(a, GL_HANGPT, v3(lean, 0, -r->bank * 0.4f));
    mtx_trs(b, v3(0, -0.926f - r->hip_h, 0.46f), 0, v3(1, 1, 1));
    gl_mtx_mul(c, a, b);
    gl_mtx_mul(out, glider, c);
}

// torso space as PEB_GLIDE poses it: origin at the hips, y up the spine, z out of the chest
void gl_body_mtx(const GlRacer* r, Mtx peb, Mtx out) {
    float sy = 1.0f + clampf(r->pose.squash, -0.4f, 0.6f), sxz = 1.0f / sqrtf(sy);
    Mtx b;
    gl_mtx_euler(b, v3(0, r->hip_h, 0), v3(0.42f + r->pose.lean, 0, 0.06f * sinf(r->pose.t * 2.1f)));
    for (int j = 0; j < 4; j++) { b[0][j] *= sxz; b[1][j] *= sy; b[2][j] *= sxz; }
    gl_mtx_mul(out, peb, b);
}

// the scarf is knotted at the back of the neck
#define NECK v3(0, 0.215f, -0.04f)

static void grip_bar(GlRacer* r, Mtx glider, Mtx body) {
    Mtx inv;
    if (!guMtxInverse(body, inv)) return;
    for (int i = 0; i < 2; i++) {
        V3 p = GL_BAR;
        p.x = i ? 0.25f : -0.25f;
        r->pose.hand_at[i] = mtx_apply(inv, mtx_apply(glider, p));
        r->pose.hand_w[i] = 1;
    }
    // home: one hand comes off the bar to wave
    float up = r->finished ? smoothstep(1.0f, 1.6f, g.race_t - r->finish_time) : 0;
    if (up > 0) {
        V3 wave = v3(-0.62f + 0.1f * sinf(r->flutter * 9.0f), -0.5f, 0.72f);
        r->pose.hand_at[0] = v3_lerp(r->pose.hand_at[0], mtx_apply(inv, mtx_apply(glider, wave)), up);
    }
}

bool gl_star_hunt(void) { return g.st && g.st->type == ST_STARS; }

// medals and records are for pilots: a dropped remote gets a few seconds of grace
bool gl_flown_by_hand(const GlRacer* r) { return !r->cpu && r->auto_t < 3.0f; }

void gl_pop(GlRacer* r, const char* text, GXColor c, float size) {
    int slot = 0;
    for (int i = 0; i < GL_POPS; i++)
        if (r->pop[i].age > r->pop[slot].age) slot = i;
    for (int i = 0; i < GL_POPS; i++)
        if (r->pop[i].age >= 1.2f) { slot = i; break; }
    GlPop* p = &r->pop[slot];
    snprintf(p->text, sizeof p->text, "%s", text);
    p->color = c;
    p->age = 0;
    p->size = size;
}

static int human_pad(int i) { return g.setup.human[i] ? g.setup.pad[i] : -1; }

static void rumble(int i, int frames) {
    int p = human_pad(i);
    if (p >= 0) input_rumble(p, frames);
}

static void shake_views(int i, float amount) {
    for (int v = 0; v < g.nviews; v++)
        if (g.view[v].racer == i) g.view[v].cam.shake = maxf(g.view[v].cam.shake, amount);
}

static float pan_for(int i) {
    if (g.nviews <= 1) return 0;
    for (int v = 0; v < g.nviews; v++)
        if (g.view[v].racer == i) return ((g.view[v].x + g.view[v].w * 0.5f) / UI_W - 0.5f) * 1.2f;
    return 0;
}

static bool audible(int i) {
    for (int v = 0; v < g.nviews; v++)
        if (g.view[v].racer == i) return true;
    return false;
}

#define SCARF_SEG 0.12f
#define PILOT_LEAN (-0.16f)   // on top of the hang pose, so the head looks ahead rather than down
static void reset_scarf(GlRacer* r) {
    Mtx gm, pm, bm;
    gl_glider_mtx(r, gm);
    gl_peb_mtx(r, gm, pm);
    gl_body_mtx(r, pm, bm);
    V3 anchor = mtx_apply(bm, NECK);
    V3 back = v3_scale(gl_racer_fwd(r), -SCARF_SEG);
    for (int k = 0; k < GL_SCARF_N; k++) r->scarf[k] = r->scarf_old[k] = v3_add(anchor, v3_scale(back, (float)k));
    r->trail_count = 0;
}

void gl_racers_init(void) {
    static const float LAT[4] = {-2.6f, 2.6f, -7.4f, 7.4f}, BACK[4] = {0, 0.8f, 4.2f, 5.0f};
    const GlRing* fin = &gC.ring[gC.nrings - 1];
    V3 fwd = v3(sinf(gC.start_yaw), 0, cosf(gC.start_yaw));
    V3 side = v3_norm(v3_cross(v3(0, 1, 0), fwd));
    for (int i = 0; i < g.n; i++) {
        GlRacer* r = &g.r[i];
        memset(r, 0, sizeof *r);
        r->cpu = !g.setup.human[i];
        r->pos = v3_add(v3_add(gC.start_pos, v3_scale(side, LAT[i])), v3_scale(fwd, -BACK[i]));
        r->pos.y = maxf(gC.start_pos.y + (i & 1) * 0.6f, gl_ground(r->pos.x, r->pos.z) + 4.0f);
        r->prev = r->pos;
        r->yaw = gC.start_yaw;
        r->speed = GL_SPD_CRUISE;
        r->boost_meter = 0.35f;
        r->next_ring = 0;
        r->last_ring = -1;
        r->miss_ring = -1;
        r->miss_t = 9;
        r->place = i + 1;
        r->ai_s = gl_line_nearest(r->pos, fin->s, gC.lap_len);
        r->ai_seed = rng_range(&g.rng, 0, 100);
        r->wind_sfx = -1;
        r->ai_thermal = -1;
        if (r->cpu) {
            int skill = g.st ? g.st->rival_skill : g.setup.cpu_skill;
            int style = g.st && g.st->rivals == 1 ? g.st->rival_style : (i + (int)(g.setup.seed % 3)) % STYLE_COUNT;
            r->ai = gl_ai_params(skill, style);
            // personalities: small per-pilot variation so cpus don't fly in lockstep
            r->ai.wobble *= rng_range(&g.rng, 0.85f, 1.15f);
            r->ai.react *= rng_range(&g.rng, 0.9f, 1.1f);
            r->ai.cruise *= rng_range(&g.rng, 0.99f, 1.01f);
            r->ai.boost_greed = clampf(r->ai.boost_greed + rng_range(&g.rng, -0.15f, 0.15f), 0.2f, 1.0f);
            r->ai_cruise0 = r->ai.cruise;
        } else {
            r->ai = AI_BOT[test_active() ? bot_level() : 1];
            r->ai.cruise = 1.0f;
            r->bot_px = UI_W * 0.5f;
            r->bot_py = UI_H * 0.5f;
        }
        for (int k = 0; k < 12; k++) { r->bot_hist[k][0] = UI_W * 0.5f; r->bot_hist[k][1] = UI_H * 0.5f; }
        pose_reset(&r->pose);
        r->pose.anim = PEB_GLIDE;
        r->pose.t = i * 0.37f;
        r->pose.lean = PILOT_LEAN;
        r->hip_h = peb_hip_height(&g.peb[i]);
        r->face = FACE_AUTO;
        for (int k = 0; k < GL_POPS; k++) r->pop[k].age = 9;
        reset_scarf(r);
    }
}

// ---------------------------------------------------------------- input

static float resp(float t) { return t * (0.55f + 0.45f * t); }
static float resp_inv(float m) { return (-0.55f + sqrtf(0.3025f + 1.8f * saturate(m))) / 0.9f; }

static void human_ctl(int i, GlCtl* c) {
    Pad* p = &g_pad[g.setup.pad[i]];
    float nx = 0, ny = 0;
    if (p->ptr_valid) {
        nx = (p->px - UI_W * 0.5f) / (UI_W * PTR_XR);
        ny = (UI_H * 0.5f - p->py) / (UI_H * PTR_YR);
    }
    float m = sqrtf(nx * nx + ny * ny), sx = 0, sy = 0;
    if (m > PTR_DZ) {
        float k = resp(saturate((m - PTR_DZ) / (1 - PTR_DZ))) / m;
        sx = clampf(nx * k, -1, 1);
        sy = clampf(ny * k, -1, 1);
    }
    // tilting a real remote adds a little extra bank; never needed
    if (!input_is_synthetic() && p->connected && fabsf(p->roll) > 0.15f)
        sx = clampf(sx + clampf((p->roll - signf(p->roll) * 0.15f) * 0.8f, -0.5f, 0.5f), -1, 1);
    float rate = p->ptr_valid ? 18.0f : 3.0f;
    c->sx = approach(c->sx, sx, rate);
    c->sy = approach(c->sy, sy, rate);
    c->boost = (p->held & BTN_A) != 0;
    c->brake = (p->held & BTN_B) != 0;
}

// ---------------------------------------------------------------- ai

static float ring_ahead(const GlRacer* r, const GlRing* k) {
    float d = gl_wrap_s(k->s - r->ai_s);
    return d > gC.lap_len * 0.5f ? d - gC.lap_len : d;
}

static V3 aim_offset(const GlRacer* r, int ring, int salt) {
    if (r->film_aim) return v3(0, 0, 0);   // filmstrip runs thread the filmed gate dead center
    // a stable per-ring, per-lap aim error from the pilot seed: skill sets its size
    float key = (float)(ring + salt * 37);
    float h = sinf(key * 12.9898f + r->ai_seed * 78.233f) * 43758.5453f;
    h -= floorf(h);
    float h2 = sinf(key * 39.346f + r->ai_seed * 11.135f) * 24634.6345f;
    h2 -= floorf(h2);
    float rr = sqrtf(h) * r->ai.wobble, a = h2 * TAU_F;
    const GlRing* k = &gC.ring[ring];
    return v3_add(v3_scale(k->a, cosf(a) * rr), v3_scale(k->b, sinf(a) * rr * 0.8f));
}

// how far along the way from a to b a glider would come too near something solid, or -1
static float blocked_at(V3 a, V3 b) {
    V3 d = v3_sub(b, a);
    float l = v3_len(d), reach = minf(l, 30.0f), last = world_solid_dist(a, NULL);
    for (float s = 2.4f; s < reach + 2.4f; s += 2.4f) {
        float at = minf(s, reach), gap = world_solid_dist(v3_add(a, v3_scale(d, at / maxf(l, 0.1f))), NULL);
        if (gap < 2.6f && gap < last) return at;
        last = gap;
    }
    return -1;
}

// a target behind a house or a rock moves to the side of it or over it, whichever opens the way first
static V3 steer_clear(GlRacer* r, V3 to) {
    static const float TRY[][2] = {{0, 5}, {6, 1}, {-6, 1}, {0, 10}, {11, 1}, {-11, 1}};   // sideways, up
    float at = blocked_at(r->pos, to);
    if (at < 0) { r->ai_dodge = 0; return to; }
    V3 d = v3_norm(v3_sub(to, r->pos)), mid = v3_add(r->pos, v3_scale(d, at)), side = v3_norm(v3(d.z, 0, -d.x));
    if (v3_dot(v3_sub(gl_line_at(r->ai_s + at), mid), side) < 0) side = v3_scale(side, -1);
    // the last choice goes first, so a pilot does not waver in front of a wall
    for (int k = r->ai_dodge ? -1 : 0; k < ARRAY_LEN(TRY); k++) {
        int c = k < 0 ? r->ai_dodge - 1 : k;
        V3 q = v3_add(mid, v3_add(v3_scale(side, TRY[c][0]), v3(0, TRY[c][1], 0)));
        if (blocked_at(r->pos, q) >= 0) continue;
        r->ai_dodge = c + 1;
        return q;
    }
    return v3_add(mid, v3(0, 12, 0));
}

// glide_traj=1 logs racer trajectories for offline course plots
static int s_dbg_traj = -1;
void gl_ai_control(int i, GlCtl* out) {
    if (s_dbg_traj < 0) s_dbg_traj = test_get_int("glide_traj", 0);
    GlRacer* r = &g.r[i];
    const GlAiParams* p = &r->ai;
    V3 target;
    bool recover = false, hunting = false;
    if (r->finished) {
        // slow victory circle around the lighthouse
        V3 c = gC.lighthouse;
        float R = 22.0f + i * 3.0f, a = r->victory_a + 0.55f * gC.dir;
        target = v3(c.x + cosf(a) * R, c.y + 15.0f + i * 2.0f, c.z + sinf(a) * R);
        target.y = maxf(target.y, gl_ground(target.x, target.z) + 8.0f);
    } else {
        const GlRing* k = &gC.ring[r->next_ring];
        float dist = v3_dist(r->pos, k->pos);
        // a pointer pilot steers with some latency, so it reads the line further ahead
        float look = 7.0f + r->speed * (r->cpu ? 0.5f : 0.68f);
        V3 aim = v3_add(k->pos, aim_offset(r, r->next_ring, r->lap));
        // pure pursuit on the racing line; the lookahead never reaches past the next ring, so the
        // line threads ring centers along their axis. a lost gate is simply missed, never chased
        float to_ring = ring_ahead(r, k);
        float la = to_ring > 0 ? clampf(to_ring, 3.0f, look) : look;
        target = gl_line_at(r->ai_s + la);
        float near = 1.0f - smoothstep(6.0f, look + 10.0f, maxf(to_ring, 0.0f));
        target = v3_add(target, v3_scale(v3_sub(aim, k->pos), near));
        // on a star hunt the stand-in human swings out for each star it still needs
        if (!r->cpu && gl_star_hunt())
            for (int q = 0; q < gC.nstar; q++) {
                float ahead = gl_wrap_s(gC.star[q].s - r->ai_s);
                if ((r->star_mask >> q) & 1 || ahead > 46.0f || ahead > maxf(to_ring, 0) + 4.0f) continue;
                target = gC.star[q].pos;
                hunting = true;
            }
        // too low for the next ring and climbing steeply: circle up in a thermal on the way,
        // staying in it until we're level with the ring
        float below = k->pos.y - r->pos.y;
        float hdist = maxf(v3_dist_xz(r->pos, k->pos), 1.0f);
        if (r->ai_thermal < 0 && below > 4.0f && below / hdist > 0.26f) {
            float bd = 70.0f;
            for (int u = 0; u < gC.nup; u++) {
                const GlUpdraft* up = &gC.up[u];
                float d = v3_dist_xz(up->base, r->pos);
                if (up->top >= k->pos.y - 1.0f && d < bd && v3_dist_xz(up->base, k->pos) < 100.0f) { bd = d; r->ai_thermal = u; }
            }
        }
        if (r->ai_thermal >= 0) {
            const GlUpdraft* up = &gC.up[r->ai_thermal];
            float bd = v3_dist_xz(up->base, r->pos);
            if (below < 0.5f || bd > 90.0f) {
                r->ai_thermal = -1;
            } else {
                // cut through the core, then wheel back in a braked turn
                float a = atan2f(r->pos.z - up->base.z, r->pos.x - up->base.x) + 1.4f * gC.dir;
                float rr = bd < up->radius ? up->radius * 0.5f : 0.0f;
                target = v3(up->base.x + cosf(a) * rr, r->pos.y + 3.0f, up->base.z + sinf(a) * rr);
                recover = true;
            }
        }
        if (!recover && p->style == STYLE_DRAFTER && r->ai_thermal < 0) {
            int best = -1;
            float bd = 42.0f;
            V3 f = gl_racer_fwd(r);
            for (int j = 0; j < g.n; j++) {
                if (j == i || g.r[j].finished) continue;
                V3 to = v3_sub(g.r[j].pos, r->pos);
                float d = v3_len(to);
                if (d < bd && v3_dot(to, f) > d * 0.6f && v3_dot(gl_racer_fwd(&g.r[j]), f) > 0.6f) { bd = d; best = j; }
            }
            if (best >= 0 && v3_dist(r->pos, k->pos) > 28.0f) {
                const GlRacer* o = &g.r[best];
                bool sling = r->draft > 0.45f && r->draft_t > 1.0f && r->boost_meter > 0.3f && bd < 10.0f;
                V3 side_v = v3_norm(v3_cross(v3(0, 1, 0), gl_racer_fwd(o)));
                V3 pocket = sling ? v3_add(o->pos, v3_scale(side_v, 3.2f)) : v3_sub(o->pos, v3_scale(gl_racer_fwd(o), 5.5f));
                target = v3_lerp(target, pocket, 0.4f);
                r->ai_sling = sling;
            } else {
                r->ai_sling = false;
            }
        }
        if (!recover && !hunting) {
            float t = g.race_t + r->ai_seed;
            V3 d = gl_line_dir(r->ai_s);
            V3 side_v = v3_norm(v3_cross(v3(0, 1, 0), d));
            float wob = p->wobble * 0.35f * saturate((dist - 10.0f) / 20.0f);
            target = v3_add(target, v3_add(v3_scale(side_v, sinf(t * 0.83f) * wob), v3(0, sinf(t * 1.21f + 1.7f) * wob * 0.6f, 0)));
        }
    }
    if (s_dbg_traj && (gfx_frame_count() % 6) == 0)
        test_log("trj %d %.1f %.1f %.1f %d %d %.1f %.1f %.1f %.1f", i, r->pos.x, r->pos.y, r->pos.z, r->next_ring, recover, target.x, target.y, target.z, r->speed);
    target = steer_clear(r, target);
    V3 d = v3_sub(target, r->pos);
    float hd = sqrtf(d.x * d.x + d.z * d.z);
    float yerr = wrap_pi(atan2f(d.x, d.z) - r->yaw);
    out->sx = clampf(-yerr * (r->cpu ? 2.6f : 2.1f), -1, 1);
    float pitch_des = atan2f(d.y + GL_SINK * 0.5f, maxf(hd, 5.0f));
    float lift = gl_updraft_lift(r->pos);
    if (lift > 2.0f && d.y > -2.0f) pitch_des = minf(pitch_des, 0.08f);   // ride the thermal, save speed
    pitch_des = clampf(pitch_des, -GL_DIVE_MAX, GL_CLIMB_MAX);
    float sy = pitch_des >= 0 ? pitch_des / GL_CLIMB_MAX : pitch_des / GL_DIVE_MAX;
    sy += (pitch_des - r->pitch) * 1.1f;
    out->sy = clampf(sy, -1, 1);
    // look ahead for terrain and pull up before it, like a pilot reading the slope
    for (int k = 1; k <= 3; k++) {
        V3 q = v3_add(r->pos, v3_scale(r->vel, 0.3f * k));
        float clear = q.y - GL_HANG - gl_ground(q.x, q.z);
        if (clear < 2.5f) out->sy = maxf(out->sy, clampf(0.4f + (2.5f - clear) * 0.25f, 0, 1));
    }
    // brake for targets close beside us and for hairpins coming up on the line
    float bend = acosf(clampf(v3_dot(gl_line_dir(r->ai_s + 4.0f), gl_line_dir(r->ai_s + 22.0f)), -1, 1));
    bool tight = hd < 22.0f && fabsf(yerr) > 0.9f;
    bool in_thermal = r->ai_thermal >= 0 && lift > 2.0f && fabsf(yerr) > 0.4f;
    out->brake = !r->finished && r->speed > 13.0f && (fabsf(yerr) > (hunting ? 0.35f : p->brake_k) || tight || in_thermal || (bend > 1.1f && r->speed > 17.0f && !recover));
    // boost on straights; greedier pilots burn more of the meter
    bool straight = v3_dot(gl_line_dir(r->ai_s), gl_line_dir(r->ai_s + 30.0f)) > 0.84f && fabsf(yerr) < 0.3f;
    if (r->ai_boost_cd > 0) r->ai_boost_cd -= DT;
    bool want = false;
    bool open = p->style == STYLE_BOOSTER ? fabsf(yerr) < 0.35f : straight;
    if (!r->finished && !recover && !hunting && open && r->ai_boost_cd <= 0 && r->ai_hold * p->ease < 0.5f) {
        if (r->boosting) want = r->boost_meter > (1.0f - p->boost_greed) * 0.5f;
        else want = r->boost_meter >= p->boost_min;
    }
    if (p->style == STYLE_DRAFTER && r->ai_sling && !r->finished) want = r->boost_meter > 0.05f;
    if (r->boosting && !want && !r->finished) r->ai_boost_cd = 1.2f + (1.0f - p->boost_greed) * 2.0f;
    out->boost = want;
}

// fuzz=1: chaotic input through the real pointer path to shake out flight edge cases
static void fuzz_drive(int i) {
    GlRacer* r = &g.r[i];
    int pad = g.setup.pad[i];
    if (r->fuzz_t <= 0) {
        int mode = rng_int(&g.rng, 6);
        r->fuzz_mode = mode;
        r->fuzz_t = rng_range(&g.rng, 0.15f, mode >= 4 ? 4.0f : 1.4f);
        r->bot_px = rng_range(&g.rng, -40.0f, UI_W + 40.0f);
        r->bot_py = rng_range(&g.rng, -40.0f, UI_H + 40.0f);
        if (mode == 4) { r->bot_px = UI_W * 0.5f; r->bot_py = UI_H; }      // full-lock dive
        if (mode == 5) { r->bot_px = 0; r->bot_py = UI_H * 0.5f; }         // fly away hard left
    }
    r->fuzz_t -= DT;
    u32 btn = 0;
    int f = (int)(g.t * 60.0f);
    if (r->fuzz_mode == 1 || r->fuzz_mode == 3) btn |= (f / 3) & 1 ? BTN_A : 0;
    if (r->fuzz_mode == 2 || r->fuzz_mode == 3) btn |= (f / 5) & 1 ? BTN_B : 0;
    if (r->fuzz_mode == 4) btn |= BTN_A;
    if (!r->disconnected) {
        sim_connect(pad, true);
        sim_point(pad, r->bot_px, r->bot_py);
    }
    sim_hold(pad, btn);
}

void gl_bot_drive(int i, bool racing) {
    GlRacer* r = &g.r[i];
    int pad = g.setup.pad[i];
    // scripted disconnects: disconnect=<slot>:<from>-<to> seconds into the race
    {
        const char* dc = test_get("disconnect", NULL);
        int slot = -1;
        float a = 0, b = 0;
        r->disconnected = false;
        if (dc && sscanf(dc, "%d:%f-%f", &slot, &a, &b) == 3 && slot == i && g.race_t >= a && g.race_t < b) r->disconnected = true;
        if (r->disconnected) { sim_connect(pad, false); sim_hold(pad, 0); return; }
    }
    if (racing && g.fuzz) { fuzz_drive(i); return; }
    GlCtl want = {0, 0, false, false};
    if (racing) gl_ai_control(i, &want);
    float M = sqrtf(want.sx * want.sx + want.sy * want.sy);
    float nx = 0, ny = 0;
    if (M > 0.01f) {
        float mm = minf(M, 1.0f);
        float m = PTR_DZ + resp_inv(mm) * (1 - PTR_DZ);
        nx = want.sx / M * m;
        ny = want.sy / M * m;
    }
    float tx = UI_W * 0.5f + nx * UI_W * PTR_XR, ty = UI_H * 0.5f - ny * UI_H * PTR_YR;
    // reaction delay, then a critically damped "hand" spring with a little tremor
    r->bot_hist[r->bot_head][0] = tx;
    r->bot_hist[r->bot_head][1] = ty;
    r->bot_head = (r->bot_head + 1) % 12;
    int lv = bot_level(), rd = (r->bot_head + 12 - BOT_LAG[lv]) % 12;
    float dx = r->bot_hist[rd][0], dy = r->bot_hist[rd][1];
    const float w = BOT_HAND[lv];
    r->bot_vx += ((dx - r->bot_px) * w * w - 2 * w * r->bot_vx) * DT;
    r->bot_vy += ((dy - r->bot_py) * w * w - 2 * w * r->bot_vy) * DT;
    r->bot_px += r->bot_vx * DT;
    r->bot_py += r->bot_vy * DT;
    float jx = sinf(g.t * 7.3f + i * 2.1f) * 1.3f + sinf(g.t * 17.9f + i) * 0.6f;
    float jy = sinf(g.t * 6.1f + i * 1.3f) * 1.1f;
    bool force_boost = racing && test_get("pause", NULL) && r->boost_meter > 0.2f;
    sim_connect(pad, true);
    sim_point(pad, clampf(r->bot_px + jx, 0, UI_W), clampf(r->bot_py + jy, 0, UI_H));
    sim_hold(pad, ((want.boost || force_boost) ? BTN_A : 0) | (want.brake ? BTN_B : 0));
}

// ---------------------------------------------------------------- race events

static void finish_racer(GlRacer* r, int i) {
    r->finished = true;
    r->crossed_line = false;
    r->finish_time = r->cross_t;
    r->finish_place = ++g.finished_count;
    r->victory_a = atan2f(r->pos.z - gC.lighthouse.z, r->pos.x - gC.lighthouse.x);
    const GlRing* fin = &gC.ring[gC.nrings - 1];
    bool win = r->finish_place == 1 && g.n > 1;
    if (win) {
        fx_burst(FX_CONFETTI, fin->pos, gl_fxn(46), 9, WHITE, 0.3f);
        sfx_play(SFX_FANFARE, 0.9f, 1, pan_for(i));
    }
    if (win || g.setup.human[i]) sfx_play(SFX_CHEER, 0.6f, 1, pan_for(i));
    if (g.st && g.st->star_penalty > 0 && !r->cpu) {
        g.penalty += (gC.nstar - __builtin_popcount(r->star_mask)) * g.st->star_penalty;
    }
    if (audible(i)) sfx_play(SFX_VOICE_YAY, 0.8f, peb_voice(&g.peb[i]), pan_for(i));
    g.crowd_cheer = 2.5f;
    r->face = FACE_HAPPY;
    r->face_t = 4.0f;
    rumble(i, 24);
    if (!g.leader_done) { g.leader_done = true; g.leader_done_t = r->finish_time; }
    char tb[16];
    gl_format_time(tb, sizeof tb, r->finish_time);
    test_log("glide: finish slot %d (%s, %s skill %d) place %d time %s laps %.2f %.2f %.2f perfects %d best_chain %d misses %d bumps %d stars %d",
             i, g.peb[i].name, r->cpu ? "cpu" : "human", g.setup.cpu_skill, r->finish_place, tb, r->lap_time[0], r->lap_time[1],
             r->lap_time[2], r->perfects, r->best_chain, r->misses, r->bumps, r->stars);
}

// two pilots can cross the line in the same step: the one who crossed first inside it wins
static void settle_finishers(void) {
    for (;;) {
        int best = -1;
        for (int i = 0; i < g.n; i++)
            if (g.r[i].crossed_line && (best < 0 || g.r[i].cross_t < g.r[best].cross_t)) best = i;
        if (best < 0) return;
        finish_racer(&g.r[best], best);
    }
}

static void advance_ring(GlRacer* r, int i);

static void pass_ring(GlRacer* r, int i, float dist) {
    const GlRing* k = &gC.ring[r->next_ring];
    bool perfect = dist <= GL_PERFECT_R;
    r->streak++;
    r->best_streak = r->streak > r->best_streak ? r->streak : r->best_streak;
    r->rings_passed++;
    r->last_ring = r->next_ring;
    r->pass_t = 0;
    r->wrong_t = 0;
    // boost economics: trailing pilots refill faster; perfect chains snowball into flow
    float behind = g.n > 1 ? (r->place - 1) / (float)(g.n - 1) : 0;
    float gain = perfect ? 0.22f : 0.10f;
    if (perfect) {
        r->perfects++;
        r->perfect_chain++;
        r->best_chain = r->perfect_chain > r->best_chain ? r->perfect_chain : r->best_chain;
        gain += 0.035f * minf((float)(r->perfect_chain - 1), 4.0f);
    } else {
        r->perfect_chain = 0;
    }
    gain *= 1.0f + 0.7f * behind;
    if (!perfect && !r->cpu && g.st && g.st->imperfect_penalty > 0) {
        g.penalty += g.st->imperfect_penalty;
        char t[24];
        snprintf(t, sizeof t, "+%.1f s", g.st->imperfect_penalty);
        gl_pop(r, t, rgb(255, 140, 110), 0.85f);
    }
    r->boost_meter = minf(1.0f, r->boost_meter + gain);
    if (k->kind == RK_BOOST) {
        r->speed = minf(maxf(r->speed, 30.0f) + 6.0f, GL_SPD_CAP);
        r->boost_ring_t = 1.0f;
        shake_views(i, 0.15f);
        if (audible(i)) sfx_play(SFX_BOOST, 0.9f, 1.1f, pan_for(i));
    }
    int chain = r->perfect_chain;
    r->pass_perfect = perfect;
    r->pass_vel = r->vel;
    // a small surge forward so the pass is felt, more for threading the center
    r->speed = minf(r->speed + (perfect ? 3.5f : 2.0f), GL_SPD_CAP);
    for (int v = 0; v < g.nviews; v++)
        if (g.view[v].racer == i) g.view[v].cam.kick = perfect ? 6.0f : 4.5f;
    if (audible(i)) {
        float pitch = 1.0f + 0.0595f * (float)(r->streak > 12 ? 12 : r->streak);
        sfx_play(SFX_RING, 0.85f, pitch, pan_for(i));
        sfx_play(SFX_DASH, 0.35f, 1.3f, pan_for(i));
        if (perfect) sfx_play(chain >= 3 ? SFX_COMBO : SFX_SPARKLE, 0.7f, 1.0f + 0.05f * minf((float)chain, 6.0f), pan_for(i));
    }
    if (perfect) {
        // the chain count lives on the hud badge; the callout stays one word
        gl_pop(r, "PERFECT", chain >= 3 ? rgb(255, 214, 110) : rgb(255, 236, 170), 0.78f + 0.04f * minf((float)chain, 5.0f));
        r->perfect_t = 0;
        r->face = chain >= 3 ? FACE_GRIN : FACE_HAPPY;
        r->face_t = 1.2f;
        r->squash = 0.25f;
        if (chain == 3 && audible(i)) sfx_play(SFX_VOICE_YAY, 0.7f, peb_voice(&g.peb[i]), pan_for(i));
        rumble(i, 8);
    } else {
        rumble(i, 6);
    }
    if (k->kind == RK_BOOST) gl_pop(r, "BOOST", rgb(120, 214, 255), 0.95f);
    advance_ring(r, i);
}

static void advance_ring(GlRacer* r, int i) {
    r->next_ring++;
    if (r->next_ring >= gC.nrings) {
        r->next_ring = 0;
        if (r->lap < 4) r->lap_time[r->lap] = r->cross_t - r->lap_start;
        r->lap_start = r->cross_t;
        r->lap++;
        if (r->lap >= gC.laps) {
            r->crossed_line = true;
        } else {
            if (r->lap == gC.laps - 1) gl_pop(r, "FINAL LAP", rgb(255, 120, 100), 1.15f);
            else {
                char t[32];
                snprintf(t, sizeof t, "LAP %d", r->lap + 1);
                gl_pop(r, t, WHITE, 1.15f);
            }
            if (audible(i)) sfx_play(SFX_WHISTLE, 0.6f, 1.1f, pan_for(i));
        }
    }
}

static void miss_ring(GlRacer* r, int i) {
    r->misses++;
    r->streak = 0;
    r->perfect_chain = 0;
    r->miss_ring = r->next_ring;
    r->miss_t = 0;
    if (g.st && g.st->miss_penalty > 0 && !r->cpu) {
        g.penalty += g.st->miss_penalty;
        char t[24];
        snprintf(t, sizeof t, "MISS  +%g s", g.st->miss_penalty);
        gl_pop(r, t, rgb(190, 196, 210), 0.8f);
    } else {
        gl_pop(r, "MISS", rgb(190, 196, 210), 0.7f);
    }
    if (audible(i)) sfx_play(SFX_UI_BACK, 0.45f, 0.7f, pan_for(i));
    advance_ring(r, i);
}

static void check_rings(GlRacer* r, int i) {
    if (r->finished || r->dnf) return;
    const GlRing* k = &gC.ring[r->next_ring];
    r->cross_t = g.race_t;
    // the wing is what players aim, but the hanging pilot is part of the silhouette too
    V3 body = v3_sub(r->pos, v3(0, 0.45f, 0)), body0 = v3_sub(r->prev, v3(0, 0.45f, 0));
    float s0 = v3_dot(v3_sub(body0, k->pos), k->n), s1 = v3_dot(v3_sub(body, k->pos), k->n);
    if (s0 < 0 && s1 >= 0) {
        float t = s0 / (s0 - s1);
        V3 hit = v3_lerp(body0, body, t);
        float dist = v3_dist(hit, k->pos);
        r->cross_t = g.race_t - DT * (1.0f - t);
        if (dist <= k->radius + GL_PASS_PAD) { pass_ring(r, i, dist); return; }
        if (dist < k->radius + 16.0f) { miss_ring(r, i); return; }
    }
    // flew past without crossing the plane near it: also a miss
    if (ring_ahead(r, k) < -10.0f && s1 > 2.0f && v3_dist(body, k->pos) < 45.0f) miss_ring(r, i);
}

enum { HIT_LAND, HIT_SEA, HIT_WALL };
static void bump(GlRacer* r, int i, int what, V3 at, float hard) {
    if (r->bump_t > 0) return;
    r->bump_t = 0.8f;
    r->bumps++;
    r->streak = 0;
    r->perfect_chain = 0;
    r->speed = maxf(GL_SPD_MIN, r->speed * (what == HIT_SEA ? 0.8f : what == HIT_WALL ? 0.95f - 0.4f * hard : 0.72f));
    if (hard > 0.5f) r->freeze_t = 4 * DT;
    r->face = hard > 0.5f ? FACE_DIZZY : FACE_SURPRISED;
    r->face_t = 1.0f;
    r->squash = -0.3f;
    if (what == HIT_SEA) {
        fx_burst(FX_SPLASH, at, gl_fxn(26), 7.5f, rgb(225, 245, 255), 0.55f);
        if (audible(i)) sfx_play(SFX_SPLASH, 0.9f, 1, pan_for(i));
    } else {
        GXColor dust = what == HIT_WALL ? rgb(232, 224, 210) : at.y < 1.4f ? rgb(244, 226, 180) : rgb(170, 210, 140);
        fx_burst(FX_PUFF, at, gl_fxn(14), 4.0f, dust, 1.3f);
        if (audible(i)) sfx_play(SFX_BUMP, 0.9f, what == HIT_WALL ? 0.85f : 1, pan_for(i));
    }
    if (audible(i)) sfx_play(SFX_VOICE_OOF, 0.8f, peb_voice(&g.peb[i]), pan_for(i));
    shake_views(i, 0.35f + hard * 0.3f);
    rumble(i, 12);
}

// the pilot, both wings and the nose are balls; whichever is deepest in something moves the glider out of it
static bool push_out(GlRacer* r, V3* n, V3* at) {
    static const float RAD[4] = {0.85f, 0.4f, 0.4f, 0.35f};
    float flat = cosf(r->bank) * 1.5f;
    V3 wing = v3(cosf(r->yaw) * flat, sinf(r->bank) * 1.5f, -sinf(r->yaw) * flat);
    V3 off[4] = {v3(0, -0.35f, 0), wing, v3_scale(wing, -1), v3(sinf(r->yaw) * 0.8f, 0, cosf(r->yaw) * 0.8f)};
    bool hit = false;
    float room = v3_len(r->vel) * DT + 0.4f;   // more than it flew in, but never a visible leap
    for (int pass = 0; pass < 4 && room > 0; pass++) {
        float deep = 0;
        for (int k = 0; k < 4; k++) {
            V3 p = v3_add(r->pos, off[k]), m;
            float in = RAD[k] - world_solid_dist(p, &m);
            if (in <= deep) continue;
            deep = in;
            *n = m;
            *at = v3_sub(p, v3_scale(m, RAD[k] - in - 0.5f));   // a little off the wall, so the dust is not cut by it
        }
        if (deep <= 0) break;
        r->pos = v3_add(r->pos, v3_scale(*n, minf(deep + 0.01f, room)));
        room -= deep;
        hit = true;
    }
    return hit;
}

// houses, the tower and big rocks: a glancing touch slides along, a square one knocks the glider back and
// turns it along the wall, so it always flies on
static void hit_solids(GlRacer* r, int i) {
    V3 n = v3(0, 1, 0), at = r->pos;
    if (r->rub_t > 0) r->rub_t -= DT;
    if (world_solid_dist(r->pos, NULL) > 2.4f || !push_out(r, &n, &at)) { r->pin_t = maxf(r->pin_t - DT * 0.5f, 0); return; }
    r->pin_t += DT;
    float in = -v3_dot(r->vel, n), hard = saturate((in - 2.0f) / 16.0f);
    if (in > 5.0f) bump(r, i, HIT_WALL, at, hard);
    else if (r->rub_t <= 0) {
        r->rub_t = 0.3f;
        fx_burst(FX_PUFF, at, gl_fxn(4), 1.6f, rgb(232, 224, 210), 0.8f);
        if (audible(i)) sfx_play(SFX_HULL_SCRAPE, 0.3f, 1.3f, pan_for(i));
        rumble(i, 3);
    }
    if (n.y > 0.6f) {   // on a roof, as on the ground
        r->vz = maxf(r->vz, in > 5.0f ? 3.5f : 1.0f);
        r->flare_t = 0.3f;
        return;
    }
    if (n.y < -0.6f) {
        r->vz = minf(r->vz, -1.5f);
        r->pitch = minf(r->pitch, -0.12f);
        return;
    }
    if (r->pin_t > 0.7f) { r->vz = maxf(r->vz, 7.0f); r->flare_t = 0.3f; }   // wedged in a corner: up and over
    V3 f = v3(sinf(r->yaw), 0, cosf(r->yaw)), out = v3_norm(v3(n.x, 0, n.z)), side = v3(out.z, 0, -out.x);
    float square = -v3_dot(f, out), along = v3_dot(f, side);
    if (r->veer_t > 0 || square < 0.02f) return;
    if (fabsf(along) < 0.3f) along = v3_dot(v3_sub(gC.ring[r->next_ring].pos, r->pos), side);
    V3 turn = v3_add(v3_scale(side, along < 0 ? -1.0f : 1.0f), v3_scale(out, 0.1f + 0.3f * square));
    r->veer_yaw = atan2f(turn.x, turn.z);
    r->veer_t = 0.3f;
    r->knock = v3_scale(out, in * 0.45f);
    r->reel = maxf(r->reel, hard);
    r->jolt += (v3_dot(turn, v3(f.z, 0, -f.x)) > 0 ? -0.6f : 0.6f) * hard;
}

static void collide(GlRacer* r, int i) {
    float h = world_island_height(r->pos.x, r->pos.z);
    bool water = h <= 0.05f;
    float gnd = maxf(h, 0);
    if (r->pos.y - GL_HANG < gnd + 0.05f) {
        float hard = saturate((-r->vel.y - 2.0f) / 10.0f);
        V3 at = v3(r->pos.x, gnd + 0.2f, r->pos.z);
        r->pos.y = gnd + GL_HANG + 0.12f;
        if (r->bump_t <= 0) {
            bump(r, i, water ? HIT_SEA : HIT_LAND, at, hard);
            r->vz = 3.5f;
        } else {
            r->vz = maxf(r->vz, 1.0f);
        }
        r->flare_t = 0.3f;
    }
    if (r->pos.y > gC.ceiling) {
        r->pos.y = gC.ceiling;
        if (r->vz > 0) r->vz = 0;
        r->pitch = minf(r->pitch, 0.0f);
    }
    hit_solids(r, i);
    r->pos.y = maxf(r->pos.y, gl_ground(r->pos.x, r->pos.z) + GL_HANG);
}

static void fly(GlRacer* r, int i) {
    if (r->freeze_t > 0) { r->freeze_t -= DT; return; }
    GlCtl* c = &r->ctl;
    bool want = c->boost && !r->finished && !g.no_boost;
    if (want && !r->boosting && r->boost_meter >= 0.1f) {
        r->boosting = true;
        r->boost_hold = 0.35f;
        if (audible(i)) sfx_play(SFX_BOOST, 0.8f, 1, pan_for(i));
        if (audible(i)) sfx_play(SFX_DASH, 0.5f, 1.2f, pan_for(i));
        rumble(i, 6);
    }
    if (r->boosting) {
        r->boost_meter -= 0.40f * DT;
        r->boost_hold -= DT;
        if (r->boost_meter <= 0) { r->boost_meter = 0; r->boosting = false; }
        else if (!want && r->boost_hold <= 0) r->boosting = false;
    }
    r->braking = c->brake && !r->boosting && !r->finished;
    float brake = r->braking ? 1.0f : 0.0f;

    float bank_max = 0.86f + 0.30f * brake;
    r->jolt = approach(r->jolt, 0, 4.5f);
    r->bank = approach(r->bank, c->sx * bank_max + r->jolt, 5.5f);
    float turn = (r->bank / 0.86f) * 1.3f * (1.0f + 0.55f * brake);
    turn *= lerpf(1.08f, 0.84f, saturate((r->speed - 16.0f) / 20.0f));
    r->yaw = wrap_pi(r->yaw - turn * DT);
    if (r->veer_t > 0) { r->veer_t -= DT; r->yaw = wrap_pi(approach_angle(r->yaw, r->veer_yaw, 9.0f)); }

    float stall = saturate((r->speed - GL_SPD_MIN) / 6.0f);
    float climb_max = lerpf(0.1f, GL_CLIMB_MAX, stall);
    climb_max = lerpf(climb_max, -0.2f, saturate((r->pos.y - (gC.ceiling - 10.0f)) / 10.0f));
    float pt = c->sy >= 0 ? c->sy * GL_CLIMB_MAX : c->sy * GL_DIVE_MAX;
    // touching down flares the nose up for a moment, whatever the pilot holds
    if (r->flare_t > 0) { r->flare_t -= DT; r->pitch = approach(r->pitch, 0.34f, 13.0f); }
    else r->pitch = approach(r->pitch, minf(pt, climb_max), 3.4f);

    // speed trades with altitude; drag pulls back toward cruise
    float flow = r->perfect_chain >= 3 ? 1.05f : 1.0f;
    float cruise = GL_SPD_CRUISE * r->ai.cruise * flow;
    if (r->finished) cruise = 15.0f;
    float acc = -GL_GRAV * sinf(r->pitch);
    acc += (cruise - r->speed) * (r->speed > cruise ? 0.30f : 0.6f);
    acc -= 13.0f * brake * saturate((r->speed - GL_SPD_MIN) / 3.0f);
    if (r->boosting) acc += 30.0f * saturate((GL_SPD_BOOST - r->speed) / 5.0f);
    acc += r->draft * 6.5f * saturate((GL_SPD_BOOST - r->speed) / 8.0f);
    r->speed = clampf(r->speed + acc * DT, GL_SPD_MIN, GL_SPD_CAP);

    float lift = gl_updraft_lift(r->pos);
    r->vz = approach(r->vz, lift - GL_SINK, lift > r->vz ? 2.6f : 4.0f);
    V3 f = gl_racer_fwd(r);
    r->knock = v3_scale(r->knock, expf(-5.0f * DT));
    r->vel = v3_add(v3_add(v3_scale(f, r->speed), v3(0, r->vz, 0)), r->knock);
    r->pos = v3_add(r->pos, v3_scale(r->vel, DT));

    // gentle magnet toward the next ring's axis on the final approach
    if (!r->finished) {
        const GlRing* k = &gC.ring[r->next_ring];
        V3 rel = v3_sub(r->pos, k->pos);
        float s = v3_dot(rel, k->n);
        if (s > -14.0f && s < 0.0f && v3_dot(f, k->n) > 0.6f) {
            V3 lat = v3_sub(rel, v3_scale(k->n, s));
            float l = v3_len(lat);
            if (l < k->radius * 1.6f && l > 0.05f) {
                float pull = 2.6f * (1.0f - (-s) / 14.0f);
                r->pos = v3_sub(r->pos, v3_scale(v3_scale(lat, 1.0f / l), minf(pull * DT, l)));
            }
        }
    }
    collide(r, i);
}

static void stars_step(GlRacer* r, int i) {
    if (r->finished) return;
    for (int s = 0; s < gC.nstar; s++) {
        GlStar* st = &gC.star[s];
        if (st->respawn > 0) continue;
        if (gl_star_hunt() && (r->star_mask >> s) & 1) continue;   // banked for good
        if (v3_dist(r->pos, st->pos) > 2.8f) continue;
        st->respawn = 12.0f;
        r->boost_meter = 1.0f;
        r->stars++;
        r->face = FACE_GRIN;
        r->face_t = 1.0f;
        r->star_mask |= 1u << s;
        if (gl_star_hunt()) {
            char t[32];
            snprintf(t, sizeof t, "STAR %d / %d", __builtin_popcount(r->star_mask), gC.nstar);
            gl_pop(r, t, rgb(255, 214, 110), 0.95f);
        } else if (!g.no_boost) {
            gl_pop(r, "BOOST FULL", rgb(255, 214, 110), 0.95f);
        }
        fx_burst(FX_SPARK, st->pos, gl_fxn(18), 8.0f, rgb(255, 226, 150), 0.45f);
        if (audible(i)) {
            sfx_play(SFX_COIN, 0.9f, 1.0f, pan_for(i));
            sfx_play(SFX_SPARKLE, 0.7f, 1.2f, pan_for(i));
        }
        rumble(i, 8);
    }
}

// inside a flat ellipsoid, as wings are wide and thin: gliders slide over each other, only a square hit knocks both
static void separate(void) {
    const float LAT = 4.7f, VERT = 2.6f, FWD = 3.0f;
    for (int i = 0; i < g.n; i++)
        for (int j = i + 1; j < g.n; j++) {
            GlRacer *a = &g.r[i], *b = &g.r[j];
            V3 d = v3_sub(a->pos, b->pos);
            if (fabsf(d.x) > LAT || fabsf(d.y) > VERT || fabsf(d.z) > LAT) continue;
            float yaw = b->yaw + wrap_pi(a->yaw - b->yaw) * 0.5f, sy = sinf(yaw), cy = cosf(yaw);
            float lat = d.x * cy - d.z * sy, fwd = d.x * sy + d.z * cy;
            float e = sqrtf(lat * lat / (LAT * LAT) + d.y * d.y / (VERT * VERT) + fwd * fwd / (FWD * FWD));
            if (e >= 1.0f) continue;
            // out along the nearest side of the ellipsoid; dead level pilots split by slot
            float up = d.y != 0 ? d.y : 0.01f, gl = lat / (LAT * LAT), gv = up / (VERT * VERT), gf = fwd / (FWD * FWD) * 0.4f;
            float gn = sqrtf(gl * gl + gv * gv + gf * gf), k = (1.0f - e) * 0.5f / maxf(gn, 1e-5f);
            V3 push = v3((gl * cy + gf * sy) * k, gv * k, (gf * cy - gl * sy) * k);
            a->pos = v3_add(a->pos, push);
            b->pos = v3_sub(b->pos, push);
            if (e < 0.5f && a->bump_t <= 0 && b->bump_t <= 0) {
                a->bump_t = b->bump_t = 0.5f;
                if (audible(i) || audible(j)) sfx_play(SFX_BOING, 0.5f, 1.2f, audible(i) ? pan_for(i) : pan_for(j));
                fx_burst(FX_PUFF, v3_lerp(a->pos, b->pos, 0.5f), gl_fxn(6), 2.0f, WHITE, 0.8f);
                float kick = lat > 0 ? -0.5f : 0.5f;
                a->jolt += kick;
                b->jolt -= kick;
                rumble(i, 5);
                rumble(j, 5);
            }
        }
}

static void drafting(void) {
    for (int i = 0; i < g.n; i++) {
        GlRacer* r = &g.r[i];
        float best = 0;
        if (!r->finished && g.phase == PH_RACE) {
            for (int j = 0; j < g.n; j++) {
                if (j == i || g.r[j].finished) continue;
                const GlRacer* o = &g.r[j];
                V3 of = gl_racer_fwd(o);
                V3 rel = v3_sub(r->pos, o->pos);
                float behind = -v3_dot(rel, of);
                if (behind < 2.0f || behind > 18.0f) continue;
                float lat = v3_len(v3_add(rel, v3_scale(of, behind)));
                float cone = 2.2f + behind * 0.14f;
                if (lat > cone) continue;
                float s = (1.0f - (behind - 2.0f) / 16.0f) * (1.0f - lat / cone);
                if (v3_dot(gl_racer_fwd(r), of) < 0.7f) continue;
                best = maxf(best, s);
            }
        }
        r->draft = approach(r->draft, saturate(best * 1.6f), best > r->draft ? 5.0f : 2.5f);
        if (r->draft > 0.25f) {
            r->draft_t += DT;
            r->boost_meter = minf(1.0f, r->boost_meter + 0.05f * r->draft * DT);
            if (r->draft_t > 0.6f && r->draft_t - DT <= 0.6f) {
                if (audible(i)) sfx_play(SFX_WIND, 0.5f, 1.4f, pan_for(i));
            }
        } else {
            r->draft_t = 0;
        }
    }
}

void gl_update_places(void) {
    // the order at the flag stands, whoever is still in the air
    if (g.phase == PH_END) return;
    int n = g.n;
    for (int i = 0; i < n; i++) {
        GlRacer* r = &g.r[i];
        if (r->finished) { r->progress = 1e6f - r->finish_place; continue; }
        const GlRing* k = &gC.ring[r->next_ring];
        const GlRing* pk = &gC.ring[(r->next_ring + gC.nrings - 1) % gC.nrings];
        float seg = gl_wrap_s(k->s - pk->s);
        float into = gl_wrap_s(r->ai_s - pk->s);
        if (into > seg + 20.0f) into = 0;
        float frac = seg > 1.0f ? clampf(into / seg, 0, 0.999f) : 0;
        r->progress = (float)(r->lap * gC.nrings + r->next_ring) + frac;
    }
    for (int i = 0; i < n; i++) g.order[i] = i;
    for (int a = 1; a < n; a++)
        for (int b = a; b > 0 && g.r[g.order[b]].progress > g.r[g.order[b - 1]].progress; b--) {
            int t = g.order[b]; g.order[b] = g.order[b - 1]; g.order[b - 1] = t;
        }
    for (int p = 0; p < n; p++) g.r[g.order[p]].place = p + 1;
}

// fun metrics: count overtakes once an order change has held for half a second
static void track_order(void) {
    int* cand = g.cand_order;
    bool same = true;
    for (int p = 0; p < g.n; p++)
        if (cand[p] != g.order[p]) same = false;
    if (!same) {
        memcpy(cand, g.order, sizeof g.cand_order);
        g.cand_t = 0;
        return;
    }
    g.cand_t += DT;
    if (g.cand_t < 0.5f) return;
    bool changed = false;
    for (int p = 0; p < g.n; p++)
        if (g.prev_order[p] != cand[p]) changed = true;
    if (!changed) return;
    int pos_old[MAX_PLAYERS], pos_new[MAX_PLAYERS];
    for (int p = 0; p < g.n; p++) { pos_old[g.prev_order[p]] = p; pos_new[cand[p]] = p; }
    for (int a = 0; a < g.n; a++)
        for (int b = a + 1; b < g.n; b++)
            if ((pos_old[a] < pos_old[b]) != (pos_new[a] < pos_new[b])) g.overtakes++;
    if (cand[0] != g.prev_order[0]) g.lead_changes++;
    memcpy(g.prev_order, cand, sizeof g.prev_order);
}

void gl_racer_visuals(GlRacer* r, float dt) {
    r->flutter += dt;
    r->pose.anim = PEB_GLIDE;
    r->pose.t += dt;
    r->pose.speed = r->speed;
    if (r->face_t > 0) { r->face_t -= dt; r->pose.face = r->face; }
    else r->pose.face = r->boosting ? FACE_DETERMINED : FACE_AUTO;
    r->tuck = approach(r->tuck, r->boost_vis > 0.5f ? 1.0f : r->braking ? -1.0f : 0.0f, 5.0f);
    r->pose.lean = PILOT_LEAN + r->pitch * 0.15f + r->tuck * 0.08f;
    r->pose.look_x = clampf(-r->ctl.sx * 0.7f, -1, 1);
    r->pose.look_y = clampf(r->ctl.sy * 0.4f, -1, 1);
    r->squash = approach(r->squash, 0, 6.0f);
    r->reel = approach(r->reel, 0, 3.0f);
    r->pose.squash = r->squash;
    for (int k = 0; k < GL_POPS; k++) r->pop[k].age += dt;
    r->pass_t += dt;
    r->perfect_t += dt;
    if (r->bump_t > 0) r->bump_t -= dt;
    if (r->boost_ring_t > 0) r->boost_ring_t -= dt;
    r->miss_t += dt;
    r->boost_vis = approach(r->boost_vis, (r->boosting || r->boost_ring_t > 0) ? 1.0f : 0.0f, 6.0f);

    // scarf: verlet chain hanging off the pilot's neck
    Mtx gm, pm, bm;
    gl_glider_mtx(r, gm);
    gl_peb_mtx(r, gm, pm);
    gl_body_mtx(r, pm, bm);
    grip_bar(r, gm, bm);
    V3 anchor = mtx_apply(bm, NECK);
    V3 side = mtx_apply_dir(gm, v3(1, 0, 0));
    V3 upv = mtx_apply_dir(gm, v3(0, 1, 0));
    r->scarf[0] = r->scarf_old[0] = anchor;
    for (int k = 1; k < GL_SCARF_N; k++) {
        V3 v = v3_scale(v3_sub(r->scarf[k], r->scarf_old[k]), 0.84f);
        r->scarf_old[k] = r->scarf[k];
        float amp = 0.003f * k * (0.5f + saturate(r->speed / 25.0f));
        V3 fl = v3_add(v3_scale(side, sinf(r->flutter * 16.0f - k * 0.9f) * amp), v3_scale(upv, cosf(r->flutter * 12.0f - k * 0.7f) * amp * 0.6f));
        r->scarf[k] = v3_add(v3_add(r->scarf[k], v), v3_add(fl, v3(0, -0.006f, 0)));
    }
    // cloth resists sharp bends
    for (int k = 1; k + 1 < GL_SCARF_N; k++) r->scarf[k] = v3_lerp(r->scarf[k], v3_lerp(r->scarf[k - 1], r->scarf[k + 1], 0.5f), 0.25f);
    for (int k = 1; k < GL_SCARF_N; k++) {
        V3 d = v3_sub(r->scarf[k], r->scarf[k - 1]);
        float l = v3_len(d);
        if (l > 1e-4f) r->scarf[k] = v3_add(r->scarf[k - 1], v3_scale(d, SCARF_SEG / l));
    }
    // wingtip vapor trails
    r->trail[0][r->trail_head] = mtx_apply(gm, v3(2.0f, -0.08f, -0.52f));
    r->trail[1][r->trail_head] = mtx_apply(gm, v3(-2.0f, -0.08f, -0.52f));
    r->trail_head = (r->trail_head + 1) % GL_TRAIL_N;
    if (r->trail_count < GL_TRAIL_N) r->trail_count++;
}

// ---------------------------------------------------------------- per-step drivers

void gl_hold_step(float t) {
    for (int i = 0; i < g.n; i++) {
        GlRacer* r = &g.r[i];
        // riding the sea breeze on the start line: gentle bob, no forward motion yet
        float base = gC.start_pos.y + (i & 1) * 0.6f;
        r->prev = r->pos;
        r->pos.y = base + sinf(t * 1.7f + i * 1.3f) * 0.22f;
        r->bank = sinf(t * 1.1f + i) * 0.06f;
        r->pitch = sinf(t * 1.4f + i * 0.7f) * 0.03f;
        r->speed = GL_SPD_CRUISE;
        if (r->cpu) { r->ctl.sx = r->ctl.sy = 0; }
        else human_ctl(i, &r->ctl);
        // the scarf still streams in the breeze: drift the old points back
        V3 back = v3_scale(gl_racer_fwd(r), -0.09f);
        for (int k = 1; k < GL_SCARF_N; k++) r->scarf_old[k] = v3_sub(r->scarf_old[k], back);
        gl_racer_visuals(r, DT);
        if (!r->cpu && test_active()) gl_bot_drive(i, false);
    }
}

void gl_race_step(void) {
    g.race_t += DT;
    for (int s = 0; s < gC.nstar; s++)
        if (gC.star[s].respawn > 0) gC.star[s].respawn -= DT;
    // how far the people have come: rivals well clear of all of them hold back, so races stay close
    float human_best = -1;
    for (int i = 0; i < g.n; i++)
        if (!g.r[i].cpu && !g.r[i].finished) human_best = maxf(human_best, g.r[i].progress);
    for (int i = 0; i < g.n; i++) {
        GlRacer* r = &g.r[i];
        r->ai_s = gl_line_nearest(r->pos, r->ai_s, 36.0f);
        // a remote that drops out mid-race hands its pilot to the autopilot until it returns
        bool lost = !r->cpu && !g_pad[g.setup.pad[i]].connected;
        if (lost != r->autopilot) {
            r->autopilot = lost;
            test_log("glide: slot %d remote %s", i, lost ? "lost, autopilot engaged" : "back, control restored");
        }
        if (lost && !r->finished) r->auto_t += DT;
        if (r->cpu || r->finished || r->autopilot) {
            GlCtl want;
            gl_ai_control(i, &want);
            float react = r->finished ? 3.0f : r->ai.react;
            r->ctl.sx = approach(r->ctl.sx, want.sx, react);
            r->ctl.sy = approach(r->ctl.sy, want.sy, react);
            r->ctl.boost = want.boost;
            r->ctl.brake = want.brake;
            if (r->cpu && !r->finished && human_best >= 0) {
                float gap = r->progress - human_best;
                r->ai_hold = saturate(gap / 2.0f);
                float pace = gap < -2.5f ? 1.025f : 1.0f - 0.45f * r->ai.ease * r->ai_hold;
                r->ai.cruise = approach(r->ai.cruise, r->ai_cruise0 * pace, 0.5f);
            }
            if (!r->cpu && test_active()) gl_bot_drive(i, false);
        } else {
            human_ctl(i, &r->ctl);
            if (test_active()) gl_bot_drive(i, true);
        }
        if (r->finished) r->victory_a += DT * 0.42f * gC.dir;
        if (!r->finished) {
            r->st_frames += 1;
            r->st_speed += r->speed;
            r->st_brake += r->braking ? DT : 0;
            r->st_boost += r->boosting ? DT : 0;
            r->st_thermal += r->ai_thermal >= 0 ? DT : 0;
        }
        fly(r, i);
        check_rings(r, i);
        r->prev = r->pos;   // before the gliders push each other apart, so a push through a hoop counts
        stars_step(r, i);
        // wrong way: heading away from the next ring for a while
        if (!r->finished) {
            const GlRing* k = &gC.ring[r->next_ring];
            V3 to = v3_sub(k->pos, r->pos);
            float dl = sqrtf(to.x * to.x + to.z * to.z);
            V3 f = gl_racer_fwd(r);
            float fl = sqrtf(f.x * f.x + f.z * f.z);
            bool away = dl > 18.0f && fl > 0.1f && (to.x * f.x + to.z * f.z) / (dl * fl) < -0.3f;
            r->wrong_t = away ? r->wrong_t + DT : 0;
        }
        gl_racer_visuals(r, DT);
        // wind loop follows the pilot's speed
        if (r->wind_sfx >= 0) {
            float sk = saturate((r->speed - 12.0f) / 24.0f);
            float vol = (0.18f + 0.55f * sk + 0.2f * r->boost_vis) / (g.nhumans > 1 ? 1.4f : 1.0f);
            sfx_loop_set(r->wind_sfx, vol, 0.75f + 0.6f * sk + (r->braking ? 0.15f : 0.0f), pan_for(i));
        }
    }
    settle_finishers();
    separate();
    drafting();
    gl_update_places();
    track_order();
}
