// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// river run: inflatable rafts racing down the gorge river from the pool under the island's
// waterfall to the lagoon, on one shared screen. the raft heads for your pointer (or tilt a
// remote held flat), A strokes with a rhythm, B back-paddles. solo is a time-trial ladder
#include "rapids.h"
#include "../../core/app.h"
#include "../../core/audio.h"
#include "../../core/crowd.h"
#include "../../core/draw2d.h"
#include "../../core/fx.h"
#include "../../core/hud.h"
#include "../../core/input.h"
#include "../../core/labels.h"
#include "../../core/mem.h"
#include "../../core/progress.h"
#include "../../core/save.h"
#include "../../core/test.h"
#include "../../core/world.h"

#include <stdio.h>

#define INTRO_T      (s_set.party ? 1.8f : 2.4f)   // party runs get a shorter look at the falls
#define COUNT_T      3.0f
#define FINISH_HOLD  2.6f
#define TALLY_T      2.4f
#define GRACE_T      14.0f           // after the winner crosses, the rest have this long
#define MAX_GAP      28.0f           // further than this behind the leader and you are scooped
#define SCOOP_T      1.3f
#define SCOOP_PEN    3.0f
#define GATE_PTS     4
static const int PLACE_PTS[MAX_RAFTS] = {50, 35, 25, 15};

enum { PH_INTRO, PH_COUNT, PH_RACE, PH_FINISH, PH_TALLY };

typedef struct {
    bool human, bot, autop;
    int pad, style, skill;
    float lost_t, auto_time;
    float away_t;                    // since the pointer was last on the screen
    bool a_was;                      // bot: A held last frame
    int place;
    int gates, pts, rank;            // as they stood when the race ended, ranked by points
    float popup_t;
    char popup[20];
    GXColor popup_c;
    Peb crew;
} Player;

static MatchSetup s_set;
static Player s_pl[MAX_RAFTS];
static int s_n, s_phase;
static float s_pt;
float g_anim;
static bool s_solo;
static int s_course, s_last_course = -1;
static TimeOfDay s_prev_time;
static Rng s_rng;
static int s_leader, s_lead_changes;
static float s_win_t;                // when the first raft crossed
static int s_nfinished;
static float s_end_t;                // the clock stops here once the race is over
static int s_hitpause;
static float s_music_layer, s_amb_vol;
static int s_upd_frame;
static bool s_paused_seen;
static float s_pause_clock;
static float s_hint_t;
static int s_hint_id, s_hints_seen;
static int s_tempo_up;
static float s_shot_air;
static bool s_shot_air_done;
// solo
static int s_medal;                  // earned this run, 0..3
static float s_solo_time;
static bool s_new_best;
static int s_ladder_pts;
// test hooks
static int s_fuzz, s_disc_at, s_disc_len, s_race_frames;
static Rng s_fuzz_rng;
static int s_fuzz_mode[MAX_RAFTS];
static float s_fuzz_t[MAX_RAFTS];
static bool s_bot_offline[MAX_RAFTS], s_disc_seen;
static float s_prev_time_chk;
static u32 s_tris_peak, s_draws_peak;

Camera g_cam;
static float s_frame_s0[MAX_RAFTS];
static float s_zoom;
static V3 s_cam_eye, s_cam_tgt;
static float s_steep, s_tail, s_cam_s;
static bool s_cam_init;

// ---------------------------------------------------------------- solo records and ghosts

#define BLOB_MAGIC 0x52
#define GHOST_HZ   10
#define GHOST_MAX  1400
typedef struct { u8 magic, version; u16 best_cs[N_COURSES]; u8 medal[N_COURSES]; } Blob;
typedef struct { s16 x, z, yaw; } GhostPt;
static GhostPt s_ghost[N_COURSES][GHOST_MAX];
static int s_ghost_n[N_COURSES];
static float s_ghost_time[N_COURSES];
static GhostPt s_rec[GHOST_MAX];
static int s_rec_n;
static GhostPt s_pace[GHOST_MAX];
static int s_pace_n;
static int s_ghost_hint;             // where on the river the ghost was last found

// until the player has a best of their own, the ghost is a hard crew's clean run, raced once at load
static void record_pace(void) {
    Raft* r = &g_raft[0];
    g_nraft = 1;
    phys_reset_raft(r, g_crs.start_s, 0, 0);
    ai_reset(0, STYLE_CLEAN, 2, 0x9ace);
    g_time = 0;
    s_pace_n = 0;
    while (!r->finished && g_time < 120.0f && s_pace_n < GHOST_MAX) {
        AiOut o = ai_update(0);
        r->aim_yaw = atan2f(o.aim_x - r->p.x, o.aim_z - r->p.z);
        r->aim_valid = true;
        r->stroke = o.stroke;
        r->back = o.back;
        float s0 = r->s;
        if ((int)(g_time * GHOST_HZ) >= s_pace_n) {
            GhostPt* g = &s_pace[s_pace_n++];
            g->x = (s16)clampf(r->p.x * 16, -32000, 32000);
            g->z = (s16)clampf(r->p.z * 16, -32000, 32000);
            g->yaw = (s16)(wrap_pi(r->yaw) * 10000.0f);
        }
        g_time += DT;
        phys_step(DT * 0.5f);
        phys_step(DT * 0.5f);
        g_nev = 0;
        if (s0 < g_crs.finish_s && r->s >= g_crs.finish_s) r->finished = true;
    }
    g_time = 0;
}

static Blob* blob(void) {
    Blob* b = (Blob*)save_game_blob("rapids");
    if (b->magic != BLOB_MAGIC || b->version != 1) {
        memset(b, 0, sizeof *b);
        b->magic = BLOB_MAGIC;
        b->version = 1;
    }
    for (int i = 0; i < N_COURSES; i++)
        if (b->medal[i] > 3) b->medal[i] = 0;
    return b;
}

static int ladder_points(void) {
    Blob* b = blob();
    int p = 0;
    for (int i = 0; i < N_COURSES; i++) p += b->medal[i];
    return p;
}

static int next_ladder_course(void) {
    Blob* b = blob();
    for (int i = 0; i < N_COURSES; i++)
        if (!b->medal[i]) return i;
    for (int i = 0; i < N_COURSES; i++)
        if (b->medal[i] < 3) return i;
    return (int)(s_set.seed % N_COURSES);
}

// ---------------------------------------------------------------- camera

static void cam_basis(const Camera* c, V3* f, V3* r, V3* u) {
    *f = v3_norm(v3_sub(c->target, c->eye));
    *r = v3_norm(v3_cross(*f, c->up));
    *u = v3_cross(*r, *f);
}

static bool proj_with(const Camera* c, V3 p, float* ux, float* uy) {
    V3 f, r, u;
    cam_basis(c, &f, &r, &u);
    V3 v = v3_sub(p, c->eye);
    float z = v3_dot(v, f);
    if (z < 0.05f) return false;
    float th = tanf(c->fovy * PI_F / 360.0f), aspect = UI_W / UI_H;
    *ux = UI_W * 0.5f + v3_dot(v, r) / (z * th * aspect) * UI_W * 0.5f;
    *uy = UI_H * 0.5f - v3_dot(v, u) / (z * th) * UI_H * 0.5f;
    return true;
}

bool cam_project(V3 p, float* ux, float* uy) { return proj_with(&g_cam, p, ux, uy); }

bool cam_pick(float ux, float uy, float plane_y, V3* hit) {
    V3 f, r, u;
    cam_basis(&g_cam, &f, &r, &u);
    float th = tanf(g_cam.fovy * PI_F / 360.0f), aspect = UI_W / UI_H;
    float nx = (ux - UI_W * 0.5f) / (UI_W * 0.5f) * th * aspect, ny = (UI_H * 0.5f - uy) / (UI_H * 0.5f) * th;
    V3 d = v3_norm(v3_add(f, v3_add(v3_scale(r, nx), v3_scale(u, ny))));
    if (d.y > -0.02f) {
        // above the horizon: aim far down the river along the ray
        *hit = v3_add(g_cam.eye, v3_scale(v3(d.x, 0, d.z), 60.0f));
        hit->y = plane_y;
        return true;
    }
    float t = (plane_y - g_cam.eye.y) / d.y;
    *hit = v3_add(g_cam.eye, v3_scale(d, t));
    return true;
}

#define HINT_T 4.5f
static float hint_alpha(void) {
    if (s_phase != PH_RACE || s_hint_id < 0) return 0;
    return saturate(s_hint_t * 3) * saturate((HINT_T - s_hint_t) * 2);
}

// the crews the camera looks after: all but one long since home. a fetched crew is waited for where it will land
static bool cam_counts(const Raft* r) {
    return !(r->finished && g_time - r->finish_t > 2.5f && s_nfinished < g_nraft);
}

// the band of the screen a raft must stay in to be readable (clear of the clock, the hint and the chips)
static bool cam_frames(const Camera* c, const Raft* r) {
    V3 f, s, u;
    cam_basis(c, &f, &s, &u);
    V3 a = v3_sub(v3_add(r->p, v3(0, 1.9f, 0)), c->eye), b = v3_sub(v3_add(r->p, v3(0, -0.2f, 0)), c->eye);
    float za = v3_dot(a, f), zb = v3_dot(b, f), k = UI_H * 0.5f / tanf(c->fovy * PI_F / 360.0f);
    if (za < 0.05f || zb < 0.05f) return false;
    float x = v3_dot(a, s) / za * k, top = UI_H * 0.5f - v3_dot(a, u) / za * k, foot = UI_H * 0.5f - v3_dot(b, u) / zb * k;
    float bot = (s_solo ? UI_H - UI_SAFE_Y - 40 : HUD_CHIPS_TOP - 16) - (hint_alpha() > 0 ? 44.0f : 0);
    return fabsf(x) < UI_W * 0.5f - UI_SAFE_X - 40 && top > UI_SAFE_Y + 92 && foot > UI_SAFE_Y + 122 && foot < bot;
}

static bool cam_fits(const Camera* c) {
    for (int i = 0; i < g_nraft; i++) if (cam_counts(&g_raft[i]) && !cam_frames(c, &g_raft[i])) return false;
    return true;
}

static float land_height(float x, float z, int* hint) {
    float s, d;
    crs_project(x, z, hint, &s, &d);
    return crs_water_y(s) + maxf(crs_wall_height(s, d), 0.0f);
}

#define LIP_NEAR  1.5f               // the closest under a ledge a crew has to be in sight
#define CAM_HIGH  1.5f               // the widest framing from above, where 1 is the widest from behind
#define CAM_STAY  0.3f               // what leaving the present framing costs
#define CAVE_CLEAR 4.2f              // how high over the water a cave can be seen through
#define MISS_LEAD 6.0f
#define MISS_HUD  4.0f
#define MISS_LAND 3.0f
#define LIP_AHEAD 0.9f               // seconds before a crew goes over that the camera starts to swing up
// no wall or cave roof between the eye and a crew, and no ledge above it now or where it is about to land
static bool cam_sees(const Camera* c, const Raft* r, float es) {
    for (int k = 0; k < g_crs.ndrop; k++) {
        float lip = g_crs.drop[k].s, ahead = r->s + r->speed * LIP_AHEAD;
        if (es > lip || ahead < lip || r->s > lip + 16.0f) continue;
        float foot = maxf(r->s < lip || r->air ? ahead : r->s, lip + LIP_NEAR);
        float y = lerpf(crs_water_y(foot) + 0.7f, c->eye.y, (foot - lip) / (foot - es));
        if (y < crs_water_y(lip - 0.6f) + 0.1f) return false;
    }
    int hint = (int)(r->s / CDS);
    V3 a = v3_add(r->p, v3(0, 0.7f, 0));
    for (int k = 1; k < 9; k++) {
        V3 p = v3_lerp(a, c->eye, k / 9.0f);
        if (p.y < land_height(p.x, p.z, &hint)) return false;
        CSample m;
        crs_sample(hint * CDS, &m);
        if (m.cave > 0.5f && p.y > m.y + CAVE_CLEAR) return false;
    }
    return true;
}

// what a framing loses: a leader behind the hud weighs most, then anyone there, then a crew behind land
static float cam_misses(const Camera* c, float lead) {
    int hint = (int)(s_cam_s / CDS);
    float es, ed, miss = 0;
    crs_project(c->eye.x, c->eye.z, &hint, &es, &ed);
    for (int i = 0; i < g_nraft; i++) {
        const Raft* r = &g_raft[i];
        if (!cam_counts(r)) continue;
        if (!cam_frames(c, r)) miss += r->s >= lead ? MISS_LEAD : MISS_HUD;
        else if (!cam_sees(c, r, es)) miss += MISS_LAND;
    }
    return miss;
}

static V3 river_at(float s, float d, float y) {
    V3 p = crs_point(s, d);
    float before = minf(s, 0.0f);   // the course starts at zero, the eye may hang a little further back
    return v3(p.x + g_crs.smp[0].tx * before, y, p.z + g_crs.smp[0].tz * before);
}

// the eye hangs over the river upstream, so a bend puts no wall in between. steep swings it up over the crews
static void cam_place(Camera* c, float tail, float lead, float d, float zoom, float steep, float cave) {
    float back = hint_alpha() > 0 ? 2.0f * zoom - 1.2f : 3.9f * zoom - 0.1f;
    float mid = (tail + lead) * 0.5f, at = lerpf(minf(mid, tail + lerpf(back, -0.1f, cave)), mid, steep);
    float dist = lerpf(8.0f, 23.0f, zoom) * lerpf(1.0f, 0.45f, steep), h = lerpf(5.2f, 16.5f, zoom) * lerpf(1.0f, 1.5f, steep);
    dist = lerpf(dist, minf(dist, 9.0f), cave);
    h = lerpf(h, minf(h, 3.5f), cave);
    CSample m;
    crs_sample(at, &m);
    d = clampf(d, -m.hw * 0.4f, m.hw * 0.4f);
    c->eye = river_at(at - dist, d, m.y + h);
    c->target = river_at(at + lerpf(3.5f + 5.0f * zoom, -1.4f - 0.2f * zoom, steep), d, m.y + 0.6f);
    c->up = v3(0, 1, 0);
    c->fovy = 50.0f;
    c->znear = 0.3f;
    c->zfar = 400.0f;
    s_cam_s = at;
}

static float cam_widest(float steep) { return lerpf(1.0f, CAM_HIGH, saturate(steep * 4)); }

// the tightest zoom at this steepness that keeps every crew in the readable band
static float cam_zoom(float tail, float lead, float d, float steep, float cave) {
    float lo = 0, hi = cam_widest(steep);
    Camera t;
    cam_place(&t, tail, lead, d, 0, steep, cave);
    if (cam_fits(&t)) return 0;
    for (int k = 0; k < 5; k++) {
        float z = (lo + hi) * 0.5f;
        cam_place(&t, tail, lead, d, z, steep, cave);
        if (cam_fits(&t)) hi = z;
        else lo = z;
    }
    return hi;
}

static void update_camera(bool snap) {
    float tail = 1e9f, lead = -1e9f, d = 0;
    int n = 0;
    for (int pass = 0; pass < 2 && !n; pass++)
        for (int i = 0; i < g_nraft; i++) {
            const Raft* r = &g_raft[i];
            if (!pass && !cam_counts(r)) continue;
            tail = minf(tail, r->s);
            lead = maxf(lead, r->s);
            d += r->d;
            n++;
        }
    d /= n;
    // when the last crew is fetched the next one may be far ahead: travel there, do not cut
    s_tail = snap ? tail : s_tail + clampf(tail - s_tail, -24.0f * DT, 24.0f * DT);
    // drop under the cave roof before the eye gets to the mouth
    float cave = 0, from = s_tail - lerpf(8.0f, 23.0f, s_zoom);
    for (int k = 0; k < 14; k++) {
        CSample cc;
        crs_sample(from - 4.0f + k * 1.5f, &cc);
        cave = maxf(cave, cc.cave);
    }
    // from above, a roof would hide the leader: be low again by the time it gets there
    CSample front;
    crs_sample(lead + 5.0f, &front);
    bool low = cave > 0.05f || front.cave > 0.3f;
    // of the tightest framings from behind to from above, the one that loses the least
    float want = 1.0f, steep = 0, best = 1e9f;
    Camera t;
    for (int j = 0; j < (low ? 1 : 5) && best > 0.25f; j++) {
        float st = j / 4.0f, z = cam_zoom(s_tail, lead, d, st, cave), miss = 1;
        // where the tightest one loses a crew, a wider one may look over the ledge
        for (int k = 0; k < 3 && miss > 0; k++, z = lerpf(z, cam_widest(st), 0.5f)) {
            cam_place(&t, s_tail, lead, d, z, st, cave);
            miss = cam_misses(&t, lead);
            float cost = miss + z + st * 0.5f + CAM_STAY * (fabsf(z - s_zoom) + fabsf(st - s_steep));
            if (cost >= best) continue;
            want = z;
            steep = st;
            best = cost;
        }
    }
    s_steep = snap ? steep : approach(s_steep, steep, steep > s_steep || low ? 2.5f : 1.5f);
    // on its way up or down it frames them from where it is
    if (fabsf(s_steep - steep) > 0.02f) want = cam_zoom(s_tail, lead, d, s_steep, cave);
    if (s_solo) want = minf(want, 0.12f);
    s_zoom = snap ? want : approach(s_zoom, want, want > s_zoom + 0.05f ? 4.0f : 1.2f);
    cam_place(&t, s_tail, lead, d, s_zoom, s_steep, cave);
    // never inside a wall, and under the roof of a cave
    int hint = (int)(s_cam_s / CDS);
    float land = land_height(t.eye.x, t.eye.z, &hint);
    CSample ce;
    crs_sample(hint * CDS, &ce);
    if (ce.cave < 0.3f) t.eye.y = maxf(t.eye.y, land + 1.6f);
    else t.eye.y = minf(t.eye.y, ce.y + 4.0f);
    float k = snap ? 1.0f : 1.0f - expf(-6.0f * DT);
    s_cam_eye = v3_lerp(s_cam_eye, t.eye, k);
    s_cam_tgt = v3_lerp(s_cam_tgt, t.target, k);
    g_cam = t;
    g_cam.eye = s_cam_eye;
    g_cam.target = s_cam_tgt;
    s_cam_init = true;
}

// the opening: from beside the falls, sweeping down to the start line
static void intro_camera(Camera* c) {
    if (s_phase != PH_INTRO && !(s_phase == PH_COUNT && s_pt < 1.2f)) return;
    float k = s_phase == PH_INTRO ? s_pt / INTRO_T : 1.0f + s_pt / 1.2f;
    float e = ease_in_out(saturate(k / 2.0f));
    CSample c0;
    crs_sample(g_crs.start_s, &c0);
    V3 fwd = v3(c0.tx, 0, c0.tz), side = v3(c0.tz, 0, -c0.tx);
    V3 start = crs_point(g_crs.start_s, 0);
    // a slow push in over the crews toward the falls, then the swing round behind them
    float push = s_phase == PH_INTRO ? s_pt / INTRO_T : 1.0f;
    // wide enough for the whole fall with the crews lined up in the foreground
    V3 eye0 = v3_add(v3_add(start, v3_scale(fwd, 16.0f - 3.0f * push)), v3_add(v3_scale(side, 2.0f), v3(0, 4.2f + push, 0)));
    V3 tgt0 = v3_add(crs_point(2.0f, 0), v3(0, 8.0f + 1.0f * push, 0));
    c->eye = v3_lerp(eye0, c->eye, e);
    c->target = v3_lerp(tgt0, c->target, e);
    c->fovy = lerpf(64.0f, c->fovy, e);
}

// d downstream of a crew, framed left of the card; returns how far to the side the water let it stand
static float finish_spot(const Raft* r, float d, float x, V3* eye, V3* tgt) {
    *eye = crs_point(r->s + d, r->d + x);
    eye->y = r->p.y + 0.9f + 0.25f * d;
    *tgt = v3_add(r->p, v3(0, 0.6f, 0));
    V3 off = v3_scale(v3_norm(v3_cross(v3_norm(v3_sub(*tgt, *eye)), v3(0, 1, 0))), (UI_W < 700 ? 0.22f : 0.2f) * d * UI_W / UI_H);
    CSample here;
    crs_sample(r->s + d, &here);
    V3 across = v3_sub(crs_point(r->s + d, 1), crs_point(r->s + d, 0));
    float at = r->d + x + v3_dot(off, across), room = maxf(here.hw - 0.9f, 0), in = clampf(at, -room, room);
    *eye = v3_add(v3_add(*eye, off), v3_scale(across, in - at));
    *tgt = v3_add(*tgt, off);
    return in - r->d;
}

// the end: a cut to the winning crew, low over the water, with the others and the gorge behind them
static void finish_camera(Camera* c) {
    static const float TRY[] = {1.5f, -1.5f, -3.5f, 3.5f, -5.5f, 5.5f};
    static float x;   // picked once at the cut, so a drifting raft cannot make it jump
    float t = s_phase == PH_FINISH ? s_pt - 1.5f : s_phase == PH_TALLY ? s_pt + FINISH_HOLD - 1.5f : 0;
    int w = 0;
    for (int i = 0; i < g_nraft; i++) if (s_pl[i].rank == 1) w = i;
    const Raft* r = &g_raft[w];
    g_star = t > 0 && r->finished ? w : -1;
    if (g_star < 0) { x = 0; return; }
    if (x == 0) {
        // most points is not always first home: the side where no other crew floats in front
        float best = -1;
        for (int k = 0; k < ARRAY_LEN(TRY) && best < 1.8f; k++) {
            float d = 5.0f, tx = TRY[k] * (r->d > 0 ? -1.0f : 1.0f), side = finish_spot(r, d, tx, &c->eye, &c->target), clear = 1.8f;
            for (int i = 0; i < g_nraft; i++) {
                if (i == w) continue;
                float ds = g_raft[i].s - r->s, dd = g_raft[i].d - r->d, u = clampf((ds * d + dd * side) / (d * d + side * side), 0.2f, 1);
                clear = minf(clear, hypotf(ds - u * d, dd - u * side));
            }
            if (clear > best) { best = clear; x = tx; }
        }
    }
    finish_spot(r, lerpf(6.4f, 4.8f, ease_out_cubic(t / 2.2f)) * (UI_W < 700 ? 1.2f : 1.0f), x, &c->eye, &c->target);
    c->fovy = 42.0f;
}

// 0 in the gorge to 1 on the lagoon, where the view opens to the sea
static float open_water(void) {
    return g_crs.estuary ? smoothstep(g_crs.finish_s - 100.0f, g_crs.finish_s - 60.0f, s_cam_s) : 0.0f;
}

void scene_fog(void) {
    float open = open_water();
    gfx_fog(world_sky_horizon(), lerpf(46.0f, 110.0f, open), lerpf(175.0f, 376.0f, open));
}

// ---------------------------------------------------------------- setup

static float pan_of(V3 p) {
    float x, y;
    if (!cam_project(p, &x, &y)) return 0;
    return clampf((x / UI_W) * 2 - 1, -1, 1) * 0.8f;
}

static float audible(V3 p) {
    float d = v3_dist(p, g_cam.eye);
    return saturate(1.3f - d / 40.0f);
}

static bool is_name_used(const char* nm) {
    for (int i = 0; i < s_n; i++)
        if (!strncmp(s_set.peb[i].name, nm, sizeof s_set.peb[i].name)) return true;
    return false;
}

static void init(const MatchSetup* setup) {
    test_exempt_frame();
    s_set = *setup;
    s_n = clampi(setup->count, 1, MAX_RAFTS);
    s_solo = s_n == 1;
    s_rng.s = setup->seed * 747796405u + 2891336453u;
    if (!s_rng.s) s_rng.s = 1;
    // ways to play: 0 is the next stretch (the ladder solo, a fresh one each time together), 1..12 a course
    int forced = test_get_int("course", 0);
    if (forced > 0) s_course = clampi(forced - 1, 0, N_COURSES - 1);
    else if (setup->variant >= 1 && setup->variant <= N_COURSES) s_course = setup->variant - 1;
    else if (s_solo && setup->human[0]) s_course = next_ladder_course();
    else {
        s_course = (int)(setup->seed % N_COURSES);
        if (s_course == s_last_course) s_course = (s_course + 1) % N_COURSES;
    }
    s_last_course = s_course;
    s_prev_time = world_time();
    world_set_time_now((TimeOfDay)crs_tod(s_course));
    // lay the river so the sun comes over the chase camera's shoulder at the start
    V3 sun;
    gfx_sun_get(&sun, NULL, NULL);
    g_crs_heading = atan2f(sun.x, sun.z) + 0.85f;
    crs_build(s_course);
    g_nraft = s_n;
    art_init();
    g_time = 0;
    g_anim = 0;
    g_nev = 0;
    s_phase = PH_INTRO;
    s_pt = 0;
    s_leader = -1;
    s_lead_changes = 0;
    s_win_t = -1;
    s_nfinished = 0;
    s_hitpause = 0;
    s_music_layer = 0;
    s_amb_vol = 0.7f;
    s_hint_t = 0;
    s_hint_id = -1;
    s_hints_seen = 0;
    s_tempo_up = 0;
    s_shot_air = 0;
    s_shot_air_done = false;
    s_medal = 0;
    s_solo_time = 0;
    s_new_best = false;
    s_paused_seen = false;
    s_tris_peak = s_draws_peak = 0;
    s_race_frames = 0;
    s_prev_time_chk = -1;
    s_rec_n = 0;
    s_cam_init = false;
    s_end_t = -1;
    for (int i = 0; i < MAX_RAFTS; i++) g_catchup[i] = 1.0f;
    s_fuzz = test_get_int("fuzz", 0);
    s_fuzz_rng.s = setup->seed * 2246822519u + 3266489917u;
    memset(s_fuzz_mode, 0, sizeof s_fuzz_mode);
    memset(s_fuzz_t, 0, sizeof s_fuzz_t);
    memset(s_bot_offline, 0, sizeof s_bot_offline);
    s_disc_at = test_get_int("disconnect_at", 0);
    s_disc_len = test_get_int("disconnect_for", 300);
    s_disc_seen = false;
    int bot_skill = clampi(test_get_int("bot_skill", 1), 0, 2);
    CSample c0;
    crs_sample(g_crs.start_s, &c0);
    int ng = peb_guest_count();
    for (int i = 0; i < s_n; i++) {
        Player* P = &s_pl[i];
        memset(P, 0, sizeof *P);
        P->human = setup->human[i];
        P->bot = P->human && test_active();
        P->pad = setup->pad[i];
        P->style = (int)((setup->seed + i * 3) % STYLE_COUNT);
        P->skill = P->human ? bot_skill : setup->cpu_skill;
        P->away_t = 9;
        // lanes go round from match to match: whichever way the first bend turns favours one of them
        int lane = (i + (int)(setup->seed / STYLE_COUNT % MAX_RAFTS)) % s_n;
        float d = (lane - (s_n - 1) * 0.5f) * START_LANE, s = crs_start_s(d);
        phys_reset_raft(&g_raft[i], s, d, 0);
        ai_reset(i, P->human ? STYLE_CLEAN : P->style, P->skill, setup->seed);
        // the bow seat goes to a guest who is not already racing
        if (ng > 0) {
            int k = (int)((setup->seed + i * 5 + 7) % (u32)ng);
            for (int tries = 0; tries < ng && is_name_used(peb_guest(k)->name); tries++) k = (k + 1) % ng;
            P->crew = *peb_guest(k);
        } else peb_random(&P->crew, setup->seed + i * 31);
        art_set_crew(i, &s_set.peb[i], &P->crew);
        if (P->bot) {
            sim_connect(P->pad, true);
            sim_hold(P->pad, 0);
        }
    }
    if (s_solo) {
        record_pace();
        phys_reset_raft(&g_raft[0], g_crs.start_s, 0, 0);
        ai_reset(0, s_pl[0].human ? STYLE_CLEAN : s_pl[0].style, s_pl[0].skill, setup->seed);
        s_ladder_pts = ladder_points();
        s_ghost_hint = (int)(g_crs.start_s / CDS);
        art_ghost(false, 0, 0, 0, 0);
    }
    audio_ambience(AMB_RIVER, false);
    audio_ambience_volume(0.7f);
    music_set_layer(0);
    world_life_focus(v3(6.5f, 2.0f, -3.5f), 10.0f);
    // the gorge hides most of the sky and only the lagoon runs show the sea: their far detail is wasted
    world_set_detail(1);
    update_camera(true);
    test_log("rapids: %d players (%d human), course %d '%s' len %.0f, %d rocks %d gates %d drops %d logs %d islands, skill %d seed %u%s",
             s_n, setup->human[0] + setup->human[1] + setup->human[2] + setup->human[3], s_course + 1, g_crs.name, g_crs.finish_s - g_crs.start_s,
             g_crs.nrock, g_crs.ngate, g_crs.ndrop, g_crs.nlog, g_crs.nisland, setup->cpu_skill, (unsigned)setup->seed, s_solo ? ", time trial" : "");
    for (int i = 0; i < s_n; i++)
        test_log("rapids slot %d: %s %s style=%s skill=%d crew=%s", i, s_pl[i].human ? "human" : "cpu", s_set.peb[i].name, STYLE_NAME[s_pl[i].style],
                 s_pl[i].skill, s_pl[i].crew.name);
}

// ---------------------------------------------------------------- input

static void popup(int i, const char* text, GXColor c) {
    Player* P = &s_pl[i];
    snprintf(P->popup, sizeof P->popup, "%s", text);
    P->popup_t = 0.001f;
    P->popup_c = c;
}

static void watch_remote(int i) {
    Player* P = &s_pl[i];
    if (!P->human) return;
    bool lost = !g_pad[P->pad].connected;
    P->lost_t = lost ? P->lost_t + DT : 0;
    if (!P->autop && P->lost_t > 0.5f) {
        P->autop = true;
        test_log("rapids: P%d disconnected, cpu covering", i + 1);
        popup(i, "CPU COVERING", rgb(200, 210, 224));
    } else if (P->autop && !lost) {
        P->autop = false;
        test_log("rapids: P%d reconnected (cpu covered %.1fs)", i + 1, P->auto_time);
        popup(i, "BACK IN", PLAYER_COLORS[i]);
    }
    if (P->autop && s_phase == PH_RACE) P->auto_time += DT;
}

// chaos on top of the bot: pointer teleports past the screen edges, mashing, pad drops
static void fuzz_input(int i, float* x, float* y, u32* btn) {
    Rng* r = &s_fuzz_rng;
    Player* P = &s_pl[i];
    s_fuzz_t[i] -= DT;
    if (s_fuzz_t[i] <= 0) {
        if (s_fuzz_mode[i] == 4) {
            sim_connect(P->pad, true);
            s_bot_offline[i] = false;
        }
        s_fuzz_mode[i] = rng_int(r, 10) == 0 ? 4 : rng_int(r, 4);
        s_fuzz_t[i] = rng_range(r, 0.6f, 2.5f);
        if (s_fuzz_mode[i] == 4) {
            sim_hold(P->pad, 0);
            sim_connect(P->pad, false);
            s_bot_offline[i] = true;
        }
    }
    switch (s_fuzz_mode[i]) {
        case 1: *x = rng_range(r, -150, UI_W + 150); *y = rng_range(r, -150, UI_H + 150); break;
        case 2: *btn = (rng_f(r) < 0.5f ? BTN_A : 0) | (rng_f(r) < 0.3f ? BTN_B : 0); break;
        case 3: *x = (s_race_frames & 1) ? -60 : UI_W + 60; *y = rng_range(r, -40, UI_H + 40); break;
        default: break;
    }
}

static void bot_drive(int i, AiOut o) {
    Player* P = &s_pl[i];
    float x = UI_W * 0.5f, y = UI_H * 0.4f;
    if (!cam_project(v3(o.aim_x, g_raft[i].p.y, o.aim_z), &x, &y)) { x = UI_W * 0.5f; y = UI_H * 0.3f; }
    u32 btn = (o.back ? BTN_B : 0);
    // a stroke is a fresh press: let go for a frame between presses
    if (o.stroke && !P->a_was) btn |= BTN_A;
    if (s_fuzz && s_phase == PH_RACE) fuzz_input(i, &x, &y, &btn);
    P->a_was = (btn & BTN_A) != 0;
    if (s_bot_offline[i]) return;
    sim_point(P->pad, x, y);
    sim_hold(P->pad, btn);
}

static void control(int i) {
    Player* P = &s_pl[i];
    Raft* r = &g_raft[i];
    watch_remote(i);
    bool live = s_phase == PH_RACE && !r->finished;
    bool cpu = !P->human || P->autop;
    AiOut o = {0, 0, false, false};
    if (cpu || P->bot) o = ai_update(i);
    if (P->bot && !P->autop) bot_drive(i, o);
    if (r->scoop_t > 0) r->stroke = false;
    r->hold = r->back = false;
    if (cpu) {
        r->aim_yaw = atan2f(o.aim_x - r->p.x, o.aim_z - r->p.z);
        r->aim_valid = true;
        r->stroke = o.stroke;
        r->back = o.back;
        art_set_aim(i, false, 0, 0);
    } else {
        const Pad* pad = &g_pad[P->pad];
        P->away_t = pad->ptr_valid ? 0 : P->away_t + DT;
        if (pad->ptr_valid) {
            V3 hit;
            cam_pick(pad->px, pad->py, r->p.y, &hit);
            float dx = hit.x - r->p.x, dz = hit.z - r->p.z;
            r->aim_valid = dx * dx + dz * dz > 0.8f * 0.8f;
            if (r->aim_valid) r->aim_yaw = atan2f(dx, dz);
            art_set_aim(i, live, hit.x, hit.z);
        } else if (pad->connected && P->away_t > 0.5f && !input_is_synthetic()) {
            // remote held flat: roll steers relative to the river. a pointer that only slipped off keeps its course
            CSample c;
            crs_sample(r->s, &c);
            // roll right turns right (screen right is a falling yaw); a small dead zone holds the line
            float roll = fabsf(pad->roll) < 0.08f ? 0.0f : pad->roll - signf(pad->roll) * 0.08f;
            r->aim_yaw = c.th - clampf(roll * 1.2f, -1.25f, 1.25f);
            r->aim_valid = true;
            art_set_aim(i, live, r->p.x + sinf(r->aim_yaw) * 4, r->p.z + cosf(r->aim_yaw) * 4);
        }
        r->stroke |= (pad->down & BTN_A) != 0;   // paddling takes it, so a press during a hit pause waits
        r->hold = (pad->held & BTN_A) != 0;
        r->back = (pad->held & BTN_B) != 0;
    }
    art_set_rhythm(i, live && !cpu);
    if (!live) {
        r->stroke = r->hold = r->back = false;
        if (s_phase < PH_RACE) {
            CSample c;
            crs_sample(r->s, &c);
            r->aim_yaw = c.th;
        }
    }
    // a finished crew drifts to the side and celebrates
    if (r->finished) {
        CSample c;
        crs_sample(r->s + 4, &c);
        r->aim_yaw = c.th;
        r->aim_valid = true;
    }
}

// ---------------------------------------------------------------- race logic

static void rumble(int i, int frames) {
    if (s_pl[i].human && !s_pl[i].autop) input_rumble(s_pl[i].pad, frames);
}

static float adjusted_time(int i) { return g_raft[i].finish_t + g_raft[i].penalty; }

static void standings(int order[MAX_RAFTS]) {
    for (int i = 0; i < g_nraft; i++) order[i] = i;
    for (int a = 0; a < g_nraft; a++)
        for (int b = a + 1; b < g_nraft; b++) {
            const Raft *ra = &g_raft[order[a]], *rb = &g_raft[order[b]];
            bool swap;
            if (ra->finished && rb->finished) swap = adjusted_time(order[b]) < adjusted_time(order[a]);
            else if (ra->finished != rb->finished) swap = rb->finished;
            else swap = rb->s - rb->penalty * 4.0f > ra->s - ra->penalty * 4.0f;
            if (swap) { int t = order[a]; order[a] = order[b]; order[b] = t; }
        }
}

static void handle_events(void) {
    for (int k = 0; k < g_nev; k++) {
        const PhysEvent* e = &g_ev[k];
        Raft* r = &g_raft[e->raft];
        float vol = audible(e->at), pan = pan_of(e->at);
        bool me = s_pl[e->raft].human;
        switch (e->kind) {
            case EV_STROKE:
                if (vol > 0.05f) sfx_play(SFX_PADDLE, (me ? 0.5f : 0.28f) * vol * (0.5f + 0.5f * e->power), 0.92f + 0.16f * r->cadence, pan);
                break;
            case EV_ROCK:
                sfx_play(SFX_RAFT_ROCK, clampf(0.25f + e->power * 0.2f, 0.25f, 0.9f) * maxf(vol, me ? 0.5f : 0), 0.9f + 0.1f * (e->raft & 1), pan);
                fx_burst(FX_SPLASH, e->at, 14 + (int)(e->power * 4), 1.6f + e->power * 0.3f, rgba(236, 246, 250, 230), 0.09f);
                rumble(e->raft, 6);
                if (e->power > 2.2f && me) { g_shake = maxf(g_shake, 0.5f); s_hitpause = 3; }
                if (me && e->power > 1.6f) sfx_play(SFX_VOICE_OOF, 0.4f, 0.95f + 0.1f * (e->raft & 1), pan);
                break;
            case EV_BANK:
                if (vol > 0.1f) sfx_play(SFX_HULL_SCRAPE, 0.25f * vol, 1.1f, pan);
                break;
            case EV_LOG:
                sfx_play(SFX_THUNK, 0.5f * maxf(vol, 0.3f), 0.8f, pan);
                fx_burst(FX_SPLASH, e->at, 10, 1.2f, rgba(236, 246, 250, 220), 0.08f);
                rumble(e->raft, 5);
                break;
            case EV_RAFT:
                sfx_play(SFX_BUMP, clampf(0.3f + e->power * 0.15f, 0.3f, 0.8f) * maxf(vol, 0.3f), 0.95f, pan);
                fx_burst(FX_SPLASH, e->at, 10, 1.2f, rgba(236, 246, 250, 220), 0.08f);
                rumble(e->raft, 4);
                rumble(e->other, 4);
                break;
            case EV_DROP_AIR:
                if (vol > 0.1f) sfx_play(r->boofed ? SFX_VOICE_YAY : SFX_VOICE_HUH, 0.5f * maxf(vol, me ? 0.6f : 0), 1.0f + 0.08f * (e->raft & 3), pan);
                if (r->boofed) popup(e->raft, "CLEAN JUMP", rgb(255, 214, 90));
                if (!s_shot_air_done && test_active()) { s_shot_air = 0.18f; s_shot_air_done = true; }
                break;
            case EV_SPLASHDOWN:
                r->splash_t = 0;
                sfx_play(SFX_SPLASH, clampf(0.35f + e->power * 0.06f, 0.35f, 0.9f) * maxf(vol, 0.3f), 1.0f, pan);
                fx_burst(FX_SPLASH, e->at, 26, 2.6f, rgba(240, 248, 252, 235), 0.11f);
                fx_burst(FX_PUFF, e->at, 4, 0.8f, rgba(240, 246, 250, 120), 0.6f);
                g_shake = maxf(g_shake, 0.25f + e->power * 0.03f);
                rumble(e->raft, 8);
                break;
            case EV_GATE:
                sfx_play(SFX_GATE_CHIME, me ? 0.6f : 0.35f * maxf(vol, 0.2f), 1.0f + 0.06f * r->gates, pan);
                fx_burst(FX_SPARK, e->at, 10, 2.0f, PLAYER_COLORS[e->raft], 0.12f);
                popup(e->raft, "GATE", PLAYER_COLORS[e->raft]);
                art_gate_taken(e->raft, e->other);
                rumble(e->raft, 3);
                break;
            case EV_PEEL:
                sfx_play(SFX_BOOST, 0.45f * maxf(vol, me ? 0.6f : 0.2f), 1.1f, pan);
                popup(e->raft, "SLINGSHOT", rgb(120, 220, 255));
                fx_burst(FX_SPLASH, e->at, 16, 2.0f, rgba(236, 246, 250, 230), 0.09f);
                break;
            case EV_BRANCH:
                sfx_play(SFX_RUSTLE, 0.6f * maxf(vol, 0.3f), 1.0f, pan);
                fx_burst(FX_CONFETTI, e->at, 8, 1.2f, rgb(96, 140, 70), 0.12f);
                rumble(e->raft, 4);
                break;
            case EV_WAVE:
                if (vol > 0.15f) sfx_play(SFX_SPLASH_SMALL, 0.4f * vol, 0.9f, pan);
                fx_burst(FX_SPLASH, e->at, 8, 1.4f, rgba(236, 246, 250, 220), 0.08f);
                break;
        }
    }
    g_nev = 0;
}

static void scoop(int i) {
    Raft* r = &g_raft[i];
    // dropped back behind the slowest raft still racing
    float tail = 1e9f, lead = -1e9f;
    for (int j = 0; j < g_nraft; j++)
        if (j != i && g_raft[j].scoop_t <= 0 && !g_raft[j].finished) lead = maxf(lead, g_raft[j].s);
    for (int j = 0; j < g_nraft; j++)
        if (j != i && g_raft[j].scoop_t <= 0 && !g_raft[j].finished) tail = minf(tail, g_raft[j].s);
    if (tail > 1e8f) for (int j = 0; j < g_nraft; j++) if (j != i) tail = minf(tail, g_raft[j].s);
    float s = maxf(r->s + 4.0f, maxf(tail - 2.0f, lead - 9.0f));
    s = minf(s, g_crs.finish_s - 6.0f);
    float d = crs_line(LINE_CLEAN, s);
    int strokes = r->strokes, good = r->good_strokes, mash = r->mashed, gates = r->gates, scoops = r->scoops, hits = r->rock_hits;
    u32 mask = r->gate_mask;
    float pen = r->penalty, cad = r->cadence;
    int boofs = r->boofs, peels = r->peels;
    phys_reset_raft(r, s, d, 0);
    r->strokes = strokes; r->good_strokes = good; r->mashed = mash; r->gates = gates; r->gate_mask = mask;
    r->rock_hits = hits; r->boofs = boofs; r->peels = peels; r->cadence = cad * 0.5f;
    r->scoops = scoops + 1;
    r->behind_t = -3.0f;
    r->penalty = pen + SCOOP_PEN;
    r->scoop_t = SCOOP_T;
    CSample c;
    crs_sample(s, &c);
    r->vx = c.tx * c.speed;
    r->vz = c.tz * c.speed;
    popup(i, "+3 s", rgb(255, 140, 120));
    sfx_play(SFX_WHISTLE, 0.35f, 1.3f, 0);
    test_log("rapids: slot %d scooped at s=%.1f, dropped at %.1f", i, r->s, s);
}

static void race_rules(void) {
    float lead_s = -1e9f;
    for (int i = 0; i < g_nraft; i++)
        if (!g_raft[i].finished && g_raft[i].scoop_t <= 0) lead_s = maxf(lead_s, g_raft[i].s);
    // the pack stays together: crews trailing the leader pull a little harder (never the leader)
    for (int i = 0; i < g_nraft; i++)
        g_catchup[i] = s_solo ? 1.0f : 1.0f + 0.2f * saturate((lead_s - g_raft[i].s - 3.0f) / 14.0f);
    for (int i = 0; i < g_nraft; i++) {
        Raft* r = &g_raft[i];
        if (r->scoop_t > 0) {
            r->scoop_t -= DT;
            if (r->scoop_t <= 0) {
                r->scoop_t = 0;
                fx_burst(FX_SPLASH, r->p, 24, 2.2f, rgba(240, 248, 252, 230), 0.11f);
                sfx_play(SFX_SPLASH, 0.5f, 1.1f, pan_of(r->p));
            }
            continue;
        }
        if (r->finished) continue;
        // finish line (checked against where the raft was before this frame's substeps)
        if (s_frame_s0[i] < g_crs.finish_s && r->s >= g_crs.finish_s) {
            r->finished = true;
            // the moment within this step, so a photo finish goes to the crew that was ahead
            r->finish_t = g_time - DT * saturate((r->s - g_crs.finish_s) / maxf(r->s - s_frame_s0[i], 1e-3f));
            s_nfinished++;
            if (s_win_t < 0) s_win_t = g_time;
            bool first = s_nfinished == 1;
            sfx_play(first ? SFX_CHEER : SFX_APPLAUSE, first ? 0.6f : 0.4f, 1.0f, pan_of(r->p));
            world_life_react(first ? LIFE_CHEER : LIFE_APPLAUSE);
            fx_burst(FX_CONFETTI, v3_add(r->p, v3(0, 2.5f, 0)), first ? 40 : 16, 3.0f, PLAYER_COLORS[i], 0.14f);
            rumble(i, 10);
            test_log("rapids: slot %d finished %d at %.2fs (+%.1f pen) gates=%d", i, s_nfinished, r->finish_t, r->penalty, r->gates);
            continue;
        }
        if (s_solo) continue;
        // too far back, or stuck: scooped and dropped back near the pack
        // only real distance scoops: a crew hidden round a bend gets an edge marker instead
        bool behind = r->s < lead_s - MAX_GAP;
        bool stuck = r->speed < 0.25f && s_phase == PH_RACE;
        r->behind_t = behind ? r->behind_t + DT : (stuck ? r->behind_t + DT * 0.12f : maxf(0, r->behind_t - DT));
        if (r->behind_t > 0.9f) { r->behind_t = -3.0f; scoop(i); }
    }
}

static void update_leader(void) {
    int order[MAX_RAFTS];
    standings(order);
    // two crews side by side keep their places until one is clearly ahead
    for (int k = 0; k + 1 < g_nraft; k++) {
        const Raft *a = &g_raft[order[k]], *b = &g_raft[order[k + 1]];
        if (s_pl[order[k + 1]].place && s_pl[order[k + 1]].place < s_pl[order[k]].place && !a->finished && a->penalty == b->penalty && a->s - b->s < 0.4f) {
            int t = order[k]; order[k] = order[k + 1]; order[k + 1] = t;
        }
    }
    for (int k = 0; k < g_nraft; k++) s_pl[order[k]].place = k + 1;
    int lead = order[0];
    if (s_leader < 0) s_leader = lead;
    else if (lead != s_leader && (g_raft[lead].finished || g_raft[lead].s > g_raft[s_leader].s + 1.0f)) {
        s_leader = lead;
        s_lead_changes++;
    }
}

// crews still on the river drift on under the results: the board does not
static void close_board(void) {
    for (int i = 0; i < g_nraft; i++) {
        s_pl[i].gates = g_raft[i].gates;
        s_pl[i].pts = PLACE_PTS[s_pl[i].place - 1] + g_raft[i].gates * GATE_PTS;
    }
    // level on points, the crew that was down the river first is ahead
    for (int i = 0; i < g_nraft; i++) {
        s_pl[i].rank = 1;
        for (int j = 0; j < g_nraft; j++)
            s_pl[i].rank += s_pl[j].pts > s_pl[i].pts || (s_pl[j].pts == s_pl[i].pts && s_pl[j].place < s_pl[i].place);
    }
}

static u16 to_cs(float t) { return (u16)clampf(t * 100.0f + 0.5f, 1, 65000); }

static void solo_finish(void) {
    Raft* r = &g_raft[0];
    s_solo_time = to_cs(r->finish_t) / 100.0f;   // judged on the time that is shown
    s_medal = s_solo_time <= g_crs.gold ? 3 : s_solo_time <= g_crs.silver ? 2 : s_solo_time <= g_crs.bronze ? 1 : 0;
    // only a run the player actually steered counts toward records
    if (s_pl[0].human && s_pl[0].auto_time < 3.0f) {
        Blob* b = blob();
        u16 cs = to_cs(s_solo_time);
        if (!b->best_cs[s_course] || cs < b->best_cs[s_course]) {
            b->best_cs[s_course] = cs;
            s_new_best = true;
        }
        if (s_medal > b->medal[s_course]) b->medal[s_course] = (u8)s_medal;
        save_commit();
        if (!s_ghost_n[s_course] || s_solo_time < s_ghost_time[s_course]) {
            memcpy(s_ghost[s_course], s_rec, sizeof(GhostPt) * s_rec_n);
            s_ghost_n[s_course] = s_rec_n;
            s_ghost_time[s_course] = s_solo_time;
        }
    }
    s_ladder_pts = ladder_points();
    test_log("rapids solo: course %d time %.2f medal %d (targets %.0f/%.0f/%.0f) best=%s ladder=%d", s_course + 1, s_solo_time, s_medal, g_crs.bronze,
             g_crs.silver, g_crs.gold, s_new_best ? "new" : "kept", s_ladder_pts);
}

static void ghost_step(void) {
    if (!s_solo) return;
    const Raft* r = &g_raft[0];
    int f = (int)(g_time * GHOST_HZ);
    if (!r->finished && f >= s_rec_n && s_rec_n < GHOST_MAX) {
        GhostPt* g = &s_rec[s_rec_n++];
        g->x = (s16)clampf(r->p.x * 16, -32000, 32000);
        g->z = (s16)clampf(r->p.z * 16, -32000, 32000);
        g->yaw = (s16)(wrap_pi(r->yaw) * 10000.0f);
    }
    int n = s_ghost_n[s_course];
    const GhostPt* gp = s_ghost[s_course];
    if (n < 2) { n = s_pace_n; gp = s_pace; }
    if (n < 2) { art_ghost(false, 0, 0, 0, 0); return; }
    float t = g_time * GHOST_HZ;
    int i = (int)t;
    if (i >= n - 1) { art_ghost(false, 0, 0, 0, 0); return; }
    float k = t - i;
    const GhostPt *a = &gp[i], *b = &gp[i + 1];
    float x = lerpf(a->x, b->x, k) / 16.0f, z = lerpf(a->z, b->z, k) / 16.0f;
    float ya = a->yaw / 10000.0f, yb = b->yaw / 10000.0f;
    Flow fl;
    crs_flow(x, z, &s_ghost_hint, &fl);
    art_ghost(true, x, z, fl.y, ya + wrap_pi(yb - ya) * k);
}

static void audio_update_race(void) {
    // the roar builds before a rapid and falls away in a pool: listen a little ahead of the pack
    float s = s_cam_s;
    float rough = 0;
    for (int k = 0; k < 5; k++) {
        CSample c;
        crs_sample(s - 4 + k * 5.0f, &c);
        rough = maxf(rough, c.rough * (k == 4 ? 0.8f : 1.0f));
    }
    float falls = saturate(1.0f - (s - 0.0f) / 45.0f);
    float target = clampf(0.42f + 0.5f * rough + 0.35f * falls, 0.3f, 1.0f);
    if (!s_paused_seen) s_amb_vol = approach(s_amb_vol, target, 1.6f);
    audio_ambience_volume(s_amb_vol);
    float sp = 0;
    int n = 0;
    for (int i = 0; i < g_nraft; i++)
        if (!g_raft[i].finished) { sp += g_raft[i].speed; n++; }
    sp = n ? sp / n : 0;
    float lay = s_phase == PH_RACE ? saturate((sp - 3.5f) / 4.0f + rough * 0.3f) : 0.0f;
    s_music_layer = approach(s_music_layer, lay, 1.2f);
    music_set_layer(s_music_layer);
    // the last stretch: the music lifts
    float lead = -1e9f;
    for (int i = 0; i < g_nraft; i++) lead = maxf(lead, g_raft[i].s);
    bool near = s_phase == PH_RACE && (g_crs.finish_s - lead) < 50.0f;
    if (near && !s_tempo_up) { music_rush(true); s_tempo_up = 1; }
}

enum { HINT_STEER, HINT_GATE, HINT_ROCK, HINT_DROP };
static void hints_update(void) {
    // one thing at a time, just before it matters; rocks and drops are explained where they are new
    if (s_phase != PH_RACE) return;
    const Raft* r = NULL;
    for (int i = 0; i < g_nraft && !r; i++)
        if (s_pl[i].human) r = &g_raft[i];
    s_hint_t += DT;
    if (!r || r->finished) { s_hint_id = -1; return; }
    if (s_hint_id >= 0 && s_hint_t < HINT_T + 0.5f) return;
    int id = -1;
    for (int k = 0; k < g_crs.ndrop; k++)
        if (g_crs.drop[k].s - r->s < 22 && g_crs.drop[k].s - r->s > 4 && s_course < 6) id = HINT_DROP;
    if (id < 0 && g_crs.ngate && g_crs.gate[0].s - r->s < 24 && g_crs.gate[0].s - r->s > 4) id = HINT_GATE;
    for (int k = 0; k < g_crs.nrock && id < 0 && s_course < 3; k++)
        if (g_crs.rock[k].s - r->s < 14 && g_crs.rock[k].s - r->s > 2 && g_time > 5) id = HINT_ROCK;
    if (g_time < 1.0f) id = HINT_STEER;
    if (id < 0 || s_hints_seen & (1 << id)) return;
    s_hints_seen |= 1 << id;
    s_hint_id = id;
    s_hint_t = 0;
}

static void checks(void);
static void scripts(void);

static bool update(void) {
    s_upd_frame = (int)gfx_frame_count();
    if (s_paused_seen) {
        test_expect(fabsf(g_time - s_pause_clock) < 1e-4f, "race clock moved while paused (%.3f -> %.3f)", s_pause_clock, g_time);
        test_log("rapids pause: resumed at clock %.2f", g_time);
        s_paused_seen = false;
    }
    g_anim += DT;
    s_pt += DT;
    g_shake = maxf(0, g_shake - DT * 1.8f);
    for (int i = 0; i < s_n; i++) control(i);
    switch (s_phase) {
        case PH_INTRO:
            if (s_pt >= INTRO_T) { s_phase = PH_COUNT; s_pt = 0; }
            break;
        case PH_COUNT:
            if (s_pt >= COUNT_T) { s_phase = PH_RACE; s_pt = 0; }
            break;
        case PH_RACE: {
            s_race_frames++;
            if (s_hitpause > 0) { s_hitpause--; break; }
            g_time += DT;
            for (int i = 0; i < g_nraft; i++) s_frame_s0[i] = g_raft[i].s;
            phys_step(DT * 0.5f);
            phys_step(DT * 0.5f);
            handle_events();
            race_rules();
            update_leader();
            ghost_step();
            hints_update();
            bool all = true;
            for (int i = 0; i < g_nraft; i++) all = all && g_raft[i].finished;
            float limit = maxf(g_crs.bronze * 1.9f, 150.0f);
            bool timeout = (s_win_t >= 0 && g_time - s_win_t > GRACE_T) || g_time > limit;
            if (all || timeout) {
                s_phase = PH_FINISH;
                s_pt = 0;
                s_end_t = g_time;
                close_board();
                for (int i = 0; i < g_nraft && all; i++) s_end_t = i ? maxf(s_end_t, g_raft[i].finish_t) : g_raft[i].finish_t;
                if (s_solo && g_raft[0].finished) solo_finish();
                sfx_play(SFX_WHISTLE, 0.6f, 1.0f, 0);
                music_finish();
                test_log("rapids: race over at %.2fs (%s)", g_time, all ? "all finished" : "time up");
            }
            break;
        }
        case PH_FINISH:
            g_time += DT;
            phys_step(DT * 0.5f);
            phys_step(DT * 0.5f);
            g_nev = 0;
            if (s_pt >= FINISH_HOLD) {
                s_phase = PH_TALLY;
                s_pt = 0;
                sfx_play(s_solo && s_medal < 1 ? SFX_AWW : SFX_FANFARE, 0.6f, 1.0f, 0);
            }
            break;
        case PH_TALLY:
            g_time += DT;
            phys_step(DT);
            g_nev = 0;
            if (s_pt >= TALLY_T) return true;
            break;
    }
    if (s_phase != PH_RACE) {
        // crews still bob and drift on the water before and after the race
        for (int i = 0; i < g_nraft; i++)
            if (s_phase < PH_RACE) {
                Raft* r = &g_raft[i];
                r->heave_v += (-r->heave * 60.0f - r->heave_v * 7.0f) * DT;
                r->heave += r->heave_v * DT;
                Flow f;
                crs_flow(r->p.x, r->p.z, &r->hint, &f);
                r->p.y = f.y + r->heave + 0.02f * sinf(g_anim * 1.7f + i);
                r->stroke_t += DT;
            }
    }
    for (int i = 0; i < s_n; i++)
        if (s_pl[i].popup_t > 0) s_pl[i].popup_t += DT;
    if (s_shot_air > 0 && (s_shot_air -= DT) <= 0) test_shot("drop_air");
    update_camera(false);
    art_update();
    audio_update_race();
    scripts();
    checks();
    return false;
}

// ---------------------------------------------------------------- test hooks

static bool bad_f(float v) { return !isfinite(v) || fabsf(v) > 1e6f; }

static void scripts(void) {
    if (!test_active() || s_phase != PH_RACE) return;
    Player* P = &s_pl[0];
    if (s_disc_at > 0 && P->human) {
        if (s_race_frames == s_disc_at) {
            sim_hold(P->pad, 0);
            sim_connect(P->pad, false);
            s_bot_offline[0] = true;
            test_log("rapids disconnect: pad %d dropped", P->pad);
        }
        if (s_race_frames == s_disc_at + 60) test_shot("disconnected_cpu_covering");
        if (s_race_frames == s_disc_at + s_disc_len) {
            sim_connect(P->pad, true);
            s_bot_offline[0] = false;
            test_log("rapids disconnect: pad %d back", P->pad);
        }
        if (P->autop) s_disc_seen = true;
    }
}

static void checks(void) {
    if (!test_active()) return;
    u32 tris = gfx_tris_last_frame(), draws = gfx_draws_last_frame();
    if (s_phase >= PH_RACE) {
        if (tris > s_tris_peak) s_tris_peak = tris;
        if (draws > s_draws_peak) s_draws_peak = draws;
    }
    test_expect(g_time >= s_prev_time_chk, "race clock went backwards");
    s_prev_time_chk = g_time;
    for (int i = 0; i < g_nraft; i++) {
        const Raft* r = &g_raft[i];
        test_expect(!bad_f(r->p.x) && !bad_f(r->p.y) && !bad_f(r->p.z) && !bad_f(r->vx) && !bad_f(r->vz) && !bad_f(r->yaw) && !bad_f(r->w),
                    "raft %d state is not finite", i);
        CSample c;
        crs_sample(r->s, &c);
        test_expect(fabsf(r->d) < c.hw + 1.0f, "raft %d left the river (d %.2f hw %.2f s %.1f)", i, r->d, c.hw, r->s);
        test_expect(r->s > -5 && r->s < g_crs.n * CDS + 2, "raft %d off the course (s %.1f)", i, r->s);
        test_expect(r->gates >= 0 && r->gates <= g_crs.ngate, "raft %d gate count %d", i, r->gates);
        test_digest_f32(r->p.x);
        test_digest_f32(r->p.z);
        test_digest_f32(r->yaw);
        test_digest_u32((u32)r->gates | (u32)r->finished << 8 | (u32)r->scoops << 16);
    }
    test_expect(s_nfinished <= g_nraft, "finish count %d", s_nfinished);
    test_digest_u32((u32)s_phase);
    test_digest_u32(s_rng.s);
    if (s_phase == PH_INTRO && s_pt > 1.2f && s_pt <= 1.2f + DT) test_shot("intro");
    if (s_phase == PH_COUNT && s_pt > 1.6f && s_pt <= 1.6f + DT) test_shot("countdown");
    if (s_phase == PH_RACE) {
        static const int at[] = {4, 14, 28, 45, 62};
        static const char* nm[] = {"early", "run", "mid", "late", "later"};
        for (int k = 0; k < 5; k++)
            if (s_race_frames == at[k] * 60) {
                test_shot(nm[k]);
                test_log("rapids t=%ds tris=%u draws=%u s=%.0f,%.0f,%.0f,%.0f zoom=%.2f", at[k], (unsigned)tris, (unsigned)draws, g_raft[0].s,
                         g_nraft > 1 ? g_raft[1].s : 0, g_nraft > 2 ? g_raft[2].s : 0, g_nraft > 3 ? g_raft[3].s : 0, s_zoom);
                art_log_cost();
            }
    }
    if (s_phase == PH_FINISH && s_pt > 0.6f && s_pt <= 0.6f + DT) test_shot("finish");
    if (s_phase == PH_TALLY && s_pt > 1.4f && s_pt <= 1.4f + DT) test_shot("tally");
}

static void log_summary(void) {
    if (!test_active()) return;
    int order[MAX_RAFTS] = {0};
    for (int i = 0; i < g_nraft; i++) order[s_pl[i].place - 1] = i;
    for (int i = 0; i < g_nraft; i++) {
        const Raft* r = &g_raft[i];
        test_log("rapids stats slot %d %s style=%s skill=%d: place=%d fin=%d t=%.2f pen=%.1f gates=%d hits=%d scoops=%d strokes=%d good=%d mash=%d boofs=%d "
                 "peels=%d auto=%.1fs",
                 i, s_pl[i].human ? "human" : "cpu", STYLE_NAME[s_pl[i].style], s_pl[i].skill, s_pl[i].place, r->finished, r->finish_t, r->penalty, s_pl[i].gates,
                 r->rock_hits, r->scoops, r->strokes, r->good_strokes, r->mashed, r->boofs, r->peels, s_pl[i].auto_time);
    }
    float margin = 0;
    if (g_nraft > 1 && g_raft[order[0]].finished && g_raft[order[1]].finished) margin = adjusted_time(order[1]) - adjusted_time(order[0]);
    else if (g_nraft > 1) margin = (g_raft[order[0]].s - g_raft[order[1]].s) / 5.0f;
    test_log("rapids fun: course=%d players=%d winner=%d winner_style=%s margin=%.2fs lead_changes=%d race_s=%.1f", s_course + 1, g_nraft, order[0],
             STYLE_NAME[s_pl[order[0]].style], margin, s_lead_changes, g_time);
    test_log("rapids budget: tris_peak=%u draws_peak=%u", (unsigned)s_tris_peak, (unsigned)s_draws_peak);
    if (s_disc_at > 0)
        test_expect(s_disc_seen && !s_pl[0].autop, "disconnect: cpu cover %s, back in control %s", s_disc_seen ? "ok" : "missing", s_pl[0].autop ? "no" : "yes");
}

// ---------------------------------------------------------------- draw: hud

static const GXColor C_INK = {26, 32, 44, 255};
static const GXColor C_ACCENT = {41, 182, 236, 255};

static const char* ordinal(int n) {
    static const char* o[] = {"1st", "2nd", "3rd", "4th"};
    return o[clampi(n - 1, 0, 3)];
}

static void fmt_time(float t, char* out, int n) {
    if (t < 0) t = 0;
    int cs = (int)(t * 100.0f + 0.5f);
    snprintf(out, n, "%d:%02d.%02d", cs / 6000, (cs / 100) % 60, cs % 100);
}

// the course card has the top of the screen until the count is nearly over, then the clock and the river come down
static float top_drop(void) { return s_phase == PH_COUNT ? 100.0f * (1.0f - ease_out_cubic(saturate((s_pt - 2.0f) * 3))) : 0; }

static void draw_clock(void) {
    char buf[16];
    fmt_time(s_end_t >= 0 ? s_end_t : g_time, buf, sizeof buf);
    float w = 150, h = 44, x = UI_W * 0.5f - w * 0.5f, y = UI_SAFE_Y + 2 - top_drop();
    d2_skew_shadow(x, y + 4, w + 5, h, 12, 0, 12, rgba(0, 16, 40, 60));
    d2_skew_rect_grad(x, y, w, h, 12, rgba(36, 46, 64, 240), rgba(20, 27, 40, 240));
    d2_skew_rect(x + w - 2, y, 7, h, 12, C_ACCENT);
    hud_digits(buf, x + w * 0.5f + 4, y + h * 0.5f + 1, 30, ALIGN_CENTER, WHITE);
}

// the river as a ribbon across the top: gates, drops, the finish and every crew on it
static void draw_progress(void) {
    float x0 = UI_SAFE_X + 12, x1 = UI_W - UI_SAFE_X - 12, y = UI_SAFE_Y + 62 - top_drop();
    float s0 = g_crs.start_s, s1 = g_crs.finish_s;
    d2_rrect(x0 - 4, y - 5, x1 - x0 + 8, 10, 5, rgba(10, 20, 34, 120));
    d2_rrect(x0, y - 2, x1 - x0, 4, 2, rgba(140, 200, 230, 200));
    for (int k = 0; k < g_crs.ngate; k++) {
        float gx = lerpf(x0, x1, saturate((g_crs.gate[k].s - s0) / (s1 - s0)));
        d2_rect(gx - 1, y - 6, 2, 12, rgba(255, 255, 255, 200));
    }
    for (int k = 0; k < g_crs.ndrop; k++) {
        float gx = lerpf(x0, x1, saturate((g_crs.drop[k].s - s0) / (s1 - s0)));
        d2_tri(gx - 5, y - 9, gx + 5, y - 9, gx, y - 3, rgba(255, 255, 255, 220));
    }
    d2_rect(x1 - 2, y - 9, 4, 18, WHITE);
    // side by side, the crew ahead covers the one behind and players cover the cpu
    int order[MAX_RAFTS];
    standings(order);
    for (int n = 2 * g_nraft - 1; n >= 0; n--) {
        int i = order[n % g_nraft];
        if (s_pl[i].human != (n < g_nraft)) continue;
        const Raft* r = &g_raft[i];
        float px = lerpf(x0, x1, saturate((r->s - s0) / (s1 - s0)));
        d2_circle(px, y, 7.5f, rgba(10, 20, 34, 160));
        d2_circle(px, y, 6, PLAYER_COLORS[i]);
    }
    if (s_solo && (s_ghost_n[s_course] > 1 || s_pace_n > 1)) {
        int i = (int)(g_time * GHOST_HZ);
        int gn = s_ghost_n[s_course] > 1 ? s_ghost_n[s_course] : s_pace_n;
        const GhostPt* gp = s_ghost_n[s_course] > 1 ? s_ghost[s_course] : s_pace;
        if (i < gn) {
            const GhostPt* g = &gp[i];
            float s, d;
            crs_project(g->x / 16.0f, g->z / 16.0f, &s_ghost_hint, &s, &d);
            float px = lerpf(x0, x1, saturate((s - s0) / (s1 - s0)));
            d2_ring(px, y, 6, 2, 0, TAU_F, rgba(220, 240, 255, 220));
        }
    }
}

static void draw_course_card(float a) {
    if (a <= 0) return;
    float w = maxf(384, text_width(g_crs.note, 16) + 40), h = 82, x = UI_SAFE_X + 8, y = UI_SAFE_Y + 4;
    d2_shadow(x, y + 4, w, h, 4, 14, rgba(0, 16, 40, (u8)(60 * a)));
    d2_rect_grad(x, y, w, h, rgba(255, 255, 255, (u8)(242 * a)), rgba(238, 241, 245, (u8)(242 * a)));
    d2_skew_rect(x - 6, y, 10, h, 8, with_alpha(C_ACCENT, a));
    char buf[48];
    snprintf(buf, sizeof buf, "STRETCH %d  \xb7  %s", s_course + 1, s_solo ? "TIME TRIAL" : "RACE");
    text_draw(buf, x + 20, y + 17, 15, ALIGN_LEFT, with_alpha(rgb(106, 114, 128), a), NO_OUTLINE);
    text_font(FONT_DISPLAY);
    text_draw(g_crs.name, x + 20, y + 40, 26, ALIGN_LEFT, with_alpha(C_INK, a), NO_OUTLINE);
    text_font(FONT_UI);
    text_draw(g_crs.note, x + 20, y + 64, 16, ALIGN_LEFT, with_alpha(rgb(106, 114, 128), a), NO_OUTLINE);
}

// a crew the camera cannot frame (round a bend, far behind) gets a marker at the screen edge
static void draw_edge_markers(void) {
    if (s_phase == PH_COUNT) return;   // the opening sweep passes over the crews
    for (int i = 0; i < g_nraft; i++) {
        const Raft* r = &g_raft[i];
        if (r->scoop_t > 0.15f || r->finished) continue;
        float x, y;
        bool front = cam_project(v3_add(r->p, v3(0, 0.6f, 0)), &x, &y);
        float x0 = UI_SAFE_X + 22, x1 = UI_W - UI_SAFE_X - 22, y0 = UI_SAFE_Y + 104, y1 = HUD_CHIPS_TOP - 22;
        if (front && x > x0 && x < x1 && y > y0 && y < y1) continue;
        if (!front) { x = UI_W * 0.5f; y = y1 + 200.0f; }
        float cx = clampf(x, x0, x1), cy = clampf(y, y0, y1);
        float ang = atan2f(x - cx, -(y - cy));
        if (fabsf(x - cx) < 0.5f && fabsf(y - cy) < 0.5f) ang = PI_F;
        d2_circle(cx, cy, 13, rgba(10, 20, 34, 150));
        d2_circle(cx, cy, 11, PLAYER_COLORS[i]);
        float ax = sinf(ang), ay = -cosf(ang);
        d2_tri(cx + ax * 19, cy + ay * 19, cx + ay * 7 + ax * 11, cy - ax * 7 + ay * 11, cx - ay * 7 + ax * 11, cy + ax * 7 + ay * 11, PLAYER_COLORS[i]);
        char tag[8];
        if (s_pl[i].human) snprintf(tag, sizeof tag, "P%d", i + 1);
        else snprintf(tag, sizeof tag, "%c", s_set.peb[i].name[0]);
        text_font(FONT_DISPLAY);
        text_draw(tag, cx, cy + 1, 13, ALIGN_CENTER, ink_on(PLAYER_COLORS[i]), NO_OUTLINE);
        text_font(FONT_UI);
    }
}

// tags name the crews at the start; after that the rafts' colours do, and only people keep a tag
static float tag_alpha(int i) {
    float a = s_pl[i].human && !s_solo ? 1.0f : 0.0f;
    return maxf(a, 1.0f - saturate((g_time - 3.0f) * 2));
}

// the ghost is only kept while the console is on, so the saved best can be a faster run than this one
static const char* ghost_name(void) {
    if (s_ghost_n[s_course] < 2) return "Pace crew";
    return to_cs(s_ghost_time[s_course]) <= blob()->best_cs[s_course] ? "Your best" : "Best today";
}

static void draw_tags(void) {
    draw_edge_markers();
    labels_begin();
    // seen from above, a tag right over the crew would cover it
    V3 ahead = v3_sub(g_cam.target, g_cam.eye);
    V3 over = v3_add(v3(0, 1.75f, 0), v3_scale(v3_norm(v3(ahead.x, 0, ahead.z)), 1.4f * s_steep));
    for (int i = 0; i < g_nraft; i++) {
        const Raft* r = &g_raft[i];
        float x, y;
        if (r->scoop_t > 0.15f || tag_alpha(i) <= 0 || !cam_project(v3_add(r->p, over), &x, &y)) continue;
        if (x < 0 || x > UI_W || y < 0 || y > UI_H) continue;
        // the countdown has the middle of the screen
        if (s_phase == PH_COUNT && fabsf(x - UI_W * 0.5f) < 150 && fabsf(y - UI_H * 0.42f) < 70) continue;
        char buf[24];
        if (s_pl[i].human && !s_solo) snprintf(buf, sizeof buf, "P%d", i + 1);
        else snprintf(buf, sizeof buf, "%s", s_set.peb[i].name);
        // tags stay below the clock and the river ribbon
        labels_add(i, x, maxf(y, UI_SAFE_Y + 104), buf, PLAYER_COLORS[i], WHITE, s_pl[i].human ? 2 : 1, tag_alpha(i));
    }
    float x, y, a;
    if (s_solo && s_phase == PH_RACE && art_ghost_tag(&x, &y, &a)) {
        y = maxf(y, UI_SAFE_Y + 104);
        if (y < UI_SAFE_Y + 222) x = minf(x, UI_W - UI_SAFE_X - 250);   // left of the medal panel
        labels_add(MAX_RAFTS, x, y, ghost_name(), rgb(92, 112, 138), WHITE, 0, 0.9f * a);
    }
    labels_draw();
    for (int i = 0; i < g_nraft; i++) {
        const Raft* r = &g_raft[i];
        Player* P = &s_pl[i];
        // callouts pop up beside their crew, right of the name tag
        if (P->human && P->popup_t > 0 && P->popup_t < 1.1f && r->scoop_t <= 0.15f && cam_project(v3_add(r->p, v3(0, 1.6f, 0)), &x, &y))
            hud_popup(clampf(x + 86, UI_SAFE_X + 80, UI_W - UI_SAFE_X - 80), clampf(y, UI_SAFE_Y + 150, HUD_CHIPS_TOP - 60), P->popup, P->popup_c, P->popup_t);
    }
}

static void draw_pointers(void) {
    if (s_phase != PH_RACE && s_phase != PH_COUNT) return;
    for (int i = 0; i < s_n; i++) {
        const Player* P = &s_pl[i];
        if (!P->human || P->autop || g_raft[i].finished) continue;
        const Pad* pad = &g_pad[P->pad];
        if (!pad->ptr_valid) continue;
        d2_pointer(clampf(pad->px, 0, UI_W), clampf(pad->py, 0, UI_H), i, (pad->held & BTN_A) ? 1.0f : 0.0f, 0.9f);
    }
}

static void draw_solo_panel(void) {
    // a 4:3 picture has no room for it beside the countdown
    float in = UI_W < 700 ? ease_out_cubic(saturate((g_time - 0.7f) * 3)) : 1.0f;
    if (in <= 0) return;
    float x = UI_W - UI_SAFE_X - 196 + 240 * (1 - in), y = UI_SAFE_Y + 84, w = 196, h = 104;
    d2_shadow(x, y + 4, w, h, 4, 12, rgba(0, 16, 40, 50));
    d2_rect_grad(x, y, w, h, rgba(255, 255, 255, 236), rgba(238, 241, 245, 236));
    static const char* nm[3] = {"Gold", "Silver", "Bronze"};
    static const GXColor mc[3] = {{246, 186, 40, 255}, {176, 186, 198, 255}, {196, 128, 76, 255}};
    float tt[3] = {g_crs.gold, g_crs.silver, g_crs.bronze};
    for (int k = 0; k < 3; k++) {
        float ry = y + 20 + k * 26;
        bool beaten = g_time > tt[k] && !g_raft[0].finished;
        d2_circle(x + 18, ry, 7, beaten ? rgba(mc[k].r, mc[k].g, mc[k].b, 90) : mc[k]);
        char buf[16];
        fmt_time(tt[k], buf, sizeof buf);
        text_draw(nm[k], x + 32, ry, 15, ALIGN_LEFT, beaten ? rgb(160, 166, 176) : C_INK, NO_OUTLINE);
        text_font(FONT_DISPLAY);
        text_draw(buf, x + w - 12, ry, 18, ALIGN_RIGHT, beaten ? rgb(160, 166, 176) : C_INK, NO_OUTLINE);
        text_font(FONT_UI);
    }
    Blob* b = blob();
    char buf[40], tb[16];
    if (b->best_cs[s_course]) {
        fmt_time(b->best_cs[s_course] / 100.0f, tb, sizeof tb);
        snprintf(buf, sizeof buf, "Best %s", tb);
    } else snprintf(buf, sizeof buf, "Racing the pace crew");
    text_draw(buf, x + 12, y + h - 13, 15, ALIGN_LEFT, rgb(106, 114, 128), NO_OUTLINE);
}

static void draw_tally(float a) {
    if (a <= 0) return;
    int order[MAX_RAFTS] = {0};
    for (int i = 0; i < g_nraft; i++) order[s_pl[i].rank - 1] = i;
    // beside the crew that won; on 4:3 the columns close up to leave them room
    bool narrow = UI_W < 700;
    float w = narrow ? 356 : 430, rh = 40, h = 65 + g_nraft * rh, x = UI_W - UI_SAFE_X - w, y = UI_H * 0.5f - h * 0.5f - 10;
    if (s_solo) h = 150;
    d2_shadow(x, y + 6, w, h, 6, 18, rgba(0, 16, 40, (u8)(70 * a)));
    d2_rect_grad(x, y, w, h, rgba(255, 255, 255, (u8)(244 * a)), rgba(236, 240, 245, (u8)(244 * a)));
    d2_rect(x, y, w, 3, with_alpha(C_ACCENT, a));
    if (s_solo) {
        char buf[48], tb[16];
        text_draw(g_crs.name, x + w * 0.5f, y + 26, 16, ALIGN_CENTER, with_alpha(rgb(106, 114, 128), a), NO_OUTLINE);
        if (g_raft[0].finished) {
            fmt_time(s_solo_time, tb, sizeof tb);
            text_font(FONT_DISPLAY);
            text_draw(tb, x + w * 0.5f, y + 64, 44, ALIGN_CENTER, with_alpha(C_INK, a), NO_OUTLINE);
            text_font(FONT_UI);
            static const char* mn[4] = {"No medal this time", "Bronze", "Silver", "Gold"};
            snprintf(buf, sizeof buf, "%s%s", mn[s_medal], s_new_best ? "  \xb7  new best" : "");
            if (s_medal) progress_draw_medal((Medal)s_medal, x + 44, y + 64, 44, s_pt);
            text_draw(buf, x + w * 0.5f, y + 104, 18, ALIGN_CENTER, with_alpha(C_INK, a), NO_OUTLINE);
        } else text_draw("Out of time", x + w * 0.5f, y + 70, 26, ALIGN_CENTER, with_alpha(C_INK, a), NO_OUTLINE);
        snprintf(buf, sizeof buf, "Ladder: %d of %d medal points", s_ladder_pts, N_COURSES * 3);
        text_draw(buf, x + w * 0.5f, y + 132, 14, ALIGN_CENTER, with_alpha(rgb(106, 114, 128), a), NO_OUTLINE);
        return;
    }
    text_draw("Standings", x + 22, y + 26, 18, ALIGN_LEFT, with_alpha(C_INK, a), NO_OUTLINE);
    static const char* const COL[] = {"Time", "Gates", "Pts"};
    const float right[] = {narrow ? 112 : 168, narrow ? 66 : 100, narrow ? 26 : 30};
    for (int k = 0; k < 3; k++) text_draw(COL[k], x + w - right[k], y + 27, 14, ALIGN_RIGHT, with_alpha(rgb(106, 114, 128), a), NO_OUTLINE);
    for (int k = 0; k < g_nraft; k++) {
        int i = order[k];
        const Raft* r = &g_raft[i];
        float ry = y + 56 + k * rh + rh * 0.5f - 4;
        d2_rect(x + 18, ry - 15, w - 36, 30, with_alpha(color_lerp(PLAYER_COLORS[i], WHITE, 0.78f), a));
        d2_rect(x + 18, ry - 15, 5, 30, with_alpha(PLAYER_COLORS[i], a));
        text_font(FONT_DISPLAY);
        text_draw(ordinal(k + 1), x + 32, ry + 1, 20, ALIGN_LEFT, with_alpha(C_INK, a), NO_OUTLINE);
        text_font(FONT_UI);
        text_draw(s_set.peb[i].name, x + 78, ry, text_fit(s_set.peb[i].name, 15, w - right[0] - 156), ALIGN_LEFT, with_alpha(C_INK, a), NO_OUTLINE);
        char tb[16], buf[16];
        if (r->finished) fmt_time(adjusted_time(i), tb, sizeof tb);
        else snprintf(tb, sizeof tb, "Out of time");
        text_draw(tb, x + w - right[0], ry, 14, ALIGN_RIGHT, with_alpha(C_INK, a), NO_OUTLINE);
        snprintf(buf, sizeof buf, "%d", s_pl[i].gates);
        text_draw(buf, x + w - right[1], ry, 14, ALIGN_RIGHT, with_alpha(C_INK, a), NO_OUTLINE);
        snprintf(buf, sizeof buf, "%d", s_pl[i].pts);
        text_font(FONT_DISPLAY);
        text_draw(buf, x + w - right[2], ry + 1, 20, ALIGN_RIGHT, with_alpha(C_INK, a), NO_OUTLINE);
        text_font(FONT_UI);
    }
}

static void draw_hud(void) {
    d2_begin();
    if (s_phase == PH_INTRO || s_phase == PH_COUNT) draw_course_card(s_phase == PH_INTRO ? saturate(s_pt * 4) : 1.0f - saturate(s_pt * 4 - 7));
    if (s_phase >= PH_COUNT && s_phase <= PH_FINISH) {
        draw_tags();
        bool was = d2_safe_exempt(top_drop() > 0 || g_time < 1.2f);
        if (top_drop() < 100.0f) { draw_clock(); draw_progress(); }
        if (s_solo && s_phase != PH_FINISH) draw_solo_panel();
        d2_safe_exempt(was);
    }
    if (s_phase == PH_COUNT || (s_phase == PH_RACE && g_time < 1.0f)) hud_countdown(s_phase == PH_COUNT ? s_pt : COUNT_T + g_time);
    if (hint_alpha() > 0) {
        static const char* H[] = {"[PTR] Point down the river to steer   [A] Stroke when the ring turns gold", "Take the gates for a push and 4 points",
                                  "[B] Back-paddle to turn tight around the rocks", "[A] Stroke right at the lip to jump the drop"};
        hud_hint(s_solo && s_hint_id == HINT_GATE ? "Take the gates for a push down the river" : H[s_hint_id], hint_alpha());
    }
    if (!s_solo && s_phase >= PH_COUNT) {
        const char* labels[MAX_PLAYERS] = {0};
        static char lb[MAX_PLAYERS][24];
        int lead_mask = 0;
        for (int i = 0; i < s_n; i++) {
            const Raft* r = &g_raft[i];
            if (s_phase >= PH_FINISH) snprintf(lb[i], sizeof lb[i], "%s  %d pts", ordinal(s_pl[i].rank), s_pl[i].pts);
            else if (s_phase == PH_COUNT) snprintf(lb[i], sizeof lb[i], "0 gates");
            else if (r->penalty > 0) snprintf(lb[i], sizeof lb[i], "%s  +%.0f s", ordinal(s_pl[i].place), r->penalty);
            else snprintf(lb[i], sizeof lb[i], "%s  %d gate%s", ordinal(s_pl[i].place), r->gates, r->gates == 1 ? "" : "s");
            labels[i] = lb[i];
            if ((s_phase >= PH_FINISH ? s_pl[i].rank : s_pl[i].place) == 1 && s_phase > PH_COUNT) lead_mask |= 1 << i;
        }
        hud_scores(&s_set, labels, lead_mask);
    }
    if (s_phase == PH_FINISH) {
        bool fin = s_solo ? g_raft[0].finished : s_nfinished > 0;
        hud_banner(fin ? "FINISH" : "TIME UP", s_pt, C_ACCENT);
    }
    if (s_phase >= PH_TALLY) draw_tally(saturate(s_pt * 3));
    draw_pointers();
}

// ---------------------------------------------------------------- draw

static void make_frustum(void) {
    V3 f, r, u;
    cam_basis(&g_cam, &f, &r, &u);
    g_fr.eye = g_cam.eye;
    g_fr.fwd = f;
    g_fr.right = r;
    g_fr.up = u;
    g_fr.tan_v = tanf(g_cam.fovy * PI_F / 360.0f);
    g_fr.tan_h = g_fr.tan_v * UI_W / UI_H;
    g_fr.far = 178.0f;
}

static void draw(void) {
    if (test_active() && s_upd_frame != (int)gfx_frame_count() && !s_paused_seen && s_phase == PH_RACE && s_upd_frame > 0) {
        // a frame without an update: the runner has the match paused
        s_paused_seen = true;
        s_pause_clock = g_time;
        test_log("rapids pause: clock held at %.2f", g_time);
    }
    Camera c = g_cam;
    intro_camera(&c);
    finish_camera(&c);
    float sh = g_shake * 0.22f * gfx_sway();
    c.eye = v3_add(c.eye, v3(sinf(g_anim * 71) * sh, cosf(g_anim * 63) * sh, 0));
    Camera keep = g_cam;
    g_cam = c;
    make_frustum();
    art_shadow_pass();
    gfx_camera(&c);
    world_draw_sky();
    float open = open_water();
    if (open > 0) world_draw_sea(0.0f);
    if (open > 0 && open < 1) terrain_draw_hills(1.0f - open, false);
    scene_fog();   // after the sky and the sea, which bring their own haze
    art_draw_scene(open <= 0);
    fx_draw();
    art_draw_effects();
    CSample cs;
    crs_sample(s_cam_s, &cs);
    gfx_bloom(lerpf(0.3f, 0.15f, cs.cave));
    draw_hud();
    g_cam = keep;
}

// ---------------------------------------------------------------- results

static void results(MatchResult* r) {
    if (s_solo) {
        snprintf(r->stat_name, sizeof r->stat_name, "Time");
        char tb[16];
        if (g_raft[0].finished) {
            fmt_time(s_solo_time, tb, sizeof tb);
            static const char* mn[4] = {"", "  Bronze", "  Silver", "  Gold"};
            snprintf(r->label[0], sizeof r->label[0], "%s%s", tb, mn[s_medal]);
            r->score[0] = 100000 - (int)(s_solo_time * 100);
        } else {
            snprintf(r->label[0], sizeof r->label[0], "Out of time");
            r->score[0] = 0;
        }
        r->record_score = s_set.human[0] && s_pl[0].auto_time < 3.0f ? s_ladder_pts : -1;
        log_summary();
        return;
    }
    snprintf(r->stat_name, sizeof r->stat_name, "Points");
    for (int i = 0; i < g_nraft; i++) {
        r->score[i] = s_pl[i].pts * 10 + MAX_RAFTS - s_pl[i].rank;
        snprintf(r->label[i], sizeof r->label[i], "%d pts", s_pl[i].pts);
    }
    r->record_score = -1;
    log_summary();
}

static void format_score(int score, char* out, int out_size) { snprintf(out, out_size, "%d of %d", score, N_COURSES * 3); }

static void shutdown(void) {
    test_exempt_frame();
    art_free();
    world_set_time(s_prev_time);
    world_life_focus(v3(0, 0, 0), 0);
    world_set_detail(0);
    music_set_tempo(1.0f);
    music_set_layer(0);
    audio_ambience_volume(1.0f);
    audio_ambience(AMB_NONE, false);
    for (int i = 0; i < s_n; i++)
        if (s_pl[i].bot) sim_hold(s_pl[i].pad, 0);
    g_nraft = 0;
}

// emblem: a raft punching through white water inside a ring
static void icon(float cx, float cy, float size, float t) {
    float s = size / 100.0f;
    d2_circle(cx, cy, 48 * s, rgb(236, 240, 244));
    d2_circle_grad(cx, cy, 45 * s, rgb(40, 120, 132), rgb(18, 64, 76));
    for (int k = 0; k < 4; k++) {
        float yy = cy - 26 * s + k * 16 * s, ph = t * 2.2f + k * 1.3f;
        for (int j = 0; j < 6; j++) {
            float xx = cx - 36 * s + j * 14 * s + sinf(ph + j) * 3 * s;
            d2_circle(xx, yy + cosf(ph + j * 0.7f) * 2 * s, (3.0f + (j & 1)) * s, rgba(236, 246, 248, 150));
        }
    }
    float bob = sinf(t * 3) * 2 * s;
    d2_circle(cx + 3 * s, cy + 6 * s + bob, 23 * s, rgba(8, 30, 40, 90));
    float px[8], py[8];
    for (int k = 0; k < 8; k++) {
        float a = k * TAU_F / 8;
        px[k] = cx + cosf(a) * 26 * s;
        py[k] = cy + sinf(a) * 15 * s + bob;
    }
    for (int k = 0; k < 8; k++) d2_circle(px[k], py[k], 7 * s, rgb(234, 98, 76));
    d2_circle(cx, cy + bob, 18 * s, rgb(234, 98, 76));
    d2_circle(cx, cy + bob, 13 * s, rgb(52, 56, 62));
    d2_line(cx + 6 * s, cy - 24 * s + bob, cx - 10 * s, cy + 20 * s + bob, 3.2f * s, rgb(30, 32, 36));
    d2_rrect(cx - 15 * s, cy + 14 * s + bob, 10 * s, 14 * s, 3 * s, rgb(246, 186, 40));
}

static const GameVariant VARIANTS[] = {
    {"Next Stretch", "Solo climbs the ladder. Together, a new stretch each time.", 1, 4},
    {"Falls Pool", "A gentle first run from the plunge pool.", 1, 4},
    {"Fern Gully", "Mossy banks, calm pools and the first logs.", 1, 4},
    {"Red Canyon", "Sandstone walls and a first ledge drop.", 1, 4},
    {"Mossy Bends", "Tight bends, low branches, a choice of channels.", 1, 4},
    {"The Staircase", "Three ledges in a row.", 1, 4},
    {"Echo Cave", "Into the mountain, under shafts of light.", 1, 4},
    {"Split Rock", "Fast and rocky, or slow with gates.", 1, 4},
    {"Boulder Garden", "Rest in the calm water behind the rocks.", 1, 4},
    {"The Narrows", "Fast water between sheer walls.", 1, 4},
    {"Thunder Steps", "Big drops, a dark cave, a run of waves.", 1, 4},
    {"Lagoon Run", "Through the forest to the open lagoon.", 1, 4},
    {"Source to Sea", "The whole river, falls to lagoon.", 1, 4},
    {NULL, NULL, 0, 0},
};

const GameDef game_rapids = {
    "rapids",
    "River Run",
    "Race rafts down the gorge. Read the water, stroke in rhythm, take the gates.",
    {"[PTR] Point where the raft should head", "[A] Stroke in a steady rhythm to build speed", "[B] Back-paddle for tight turns", "[TILT] Or hold the remote flat and tilt to steer"},
    {40, 140, 170, 255},
    MUS_RAPIDS,
    1,
    4,
    init,
    update,
    draw,
    results,
    shutdown,
    icon,
    format_score,
    VARIANTS,
    .goal = "Finish near the front and take the gates. Most points wins.",
    .goal_solo = "One stretch of the gorge against the clock. Beat its times for a medal.",
};
