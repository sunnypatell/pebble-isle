// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// pier puck: a fast puck game on a lacquered deck table at the end of the pier. the mallet
// follows your pointer; A plants it for a heavy strike, B lunges. 1v1 and 2v2 on the long
// table, three or four players on the square one with a goal each
#include "puck.h"
#include "../../core/app.h"
#include "../../core/audio.h"
#include "../../core/crowd.h"
#include "../../core/draw2d.h"
#include "../../core/fx.h"
#include "../../core/hud.h"
#include "../../core/input.h"
#include "../../core/labels.h"
#include "../../core/mem.h"
#include "../../core/test.h"
#include "../../core/world.h"
#include "../../core/world_life.h"

#include <stdio.h>
#include <stdlib.h>

#define WIN_SCORE   7
#define PLAY_TIME   120.0f
#define FRENZY_AT   25.0f          // seconds left when the extra pucks drop
#define INTRO_TIME  3.0f
#define GOAL_TIME   1.75f
#define SERVE_TIME  0.7f
#define FINISH_TIME 2.4f
#define TALLY_TIME  3.6f
#define SHOT_CLOCK  8.0f
#define REC_N       96
#define WIN_HOLD    0.5f           // the winning goal drops in full view before the replay cuts in
#define REPLAY_FR   78             // frames the replay shows, that half second included
#define REPLAY_RATE 30.0f          // recorded frames a second: half speed
#define LADDER_TIME 75.0f

// ---------------------------------------------------------------- the solo ladder

typedef struct {
    const char* name;
    const char* twist;
    int style, skill, bumpers;
    bool gate, narrow, two, small, fast;
} Stage;

static const Stage STAGES[] = {
    {"Opening Rally", "First to three.", ST_WALL, 0, 0, false, false, false, false, false},
    {"Quick Hands", "A rusher who never lets up.", ST_RUSHER, 0, 0, false, false, false, false, false},
    {"Brass Posts", "Two bumpers on the center line.", ST_SNIPER, 0, 2, false, false, false, false, false},
    {"Tight Mouths", "Narrow goals.", ST_WALL, 1, 0, false, true, false, false, false},
    {"Double Trouble", "Two pucks at once.", ST_TRICKSTER, 1, 0, false, false, true, false, false},
    {"The Gate", "A sliding gate on the center line.", ST_RUSHER, 1, 0, true, false, false, false, false},
    {"Slick Lacquer", "A faster puck that barely slows.", ST_SNIPER, 1, 0, false, false, false, false, true},
    {"Small Hands", "You play a smaller mallet.", ST_WALL, 2, 0, false, false, false, true, false},
    {"Pinball", "Four bumpers and narrow goals.", ST_TRICKSTER, 2, 4, false, true, false, false, false},
    {"Rush Hour", "The gate and a fast puck.", ST_RUSHER, 2, 0, true, false, false, false, true},
    {"Crossfire", "Two pucks among the bumpers.", ST_SNIPER, 2, 2, false, false, true, false, false},
    {"Pier Champion", "Gate, narrow goals, fast puck.", ST_TRICKSTER, 2, 0, true, true, false, false, true},
};
#define N_STAGES ARRAY_LEN(STAGES)

#define C_ACCENT rgb(41, 182, 236)
#define C_INK    rgb(28, 32, 44)
#define C_BRASS2 rgb(230, 184, 96)

enum { PH_INTRO, PH_PLAY, PH_GOAL, PH_SERVE, PH_REPLAY, PH_CLEAR, PH_FINISH, PH_TALLY };

int g_mode;
float g_cam_k = 1;

typedef struct {
    bool human, bot, autop;
    int pad, side, stand, style, skill;
    float lost_t, auto_time;
    V2 aim;
    bool a_held;
    V3 at;
    float yaw, grip;           // grip: both hands on the cue (1) or off it (0)
    V3 hand[2], miss[2];       // where each hand should have been drawn, and how far the pose keeps it off
    PebPose pose;
    float mood_t;
    PebAnim mood;
    PebFace face;
    int hits, goals, own_goals, lunges, heavies;
} Player;

typedef struct { V2 pp[MAX_PUCKS], mp[MAX_MALLETS]; float py[MAX_PUCKS], pa[MAX_PUCKS]; u8 live, sink; } Rec;

static MatchSetup s_set;
static Rng s_rng;
static int s_n, s_nmal, s_nside, s_phase, s_win;
static float s_pt, s_clock, s_time_total;
static int s_play_frames;
static Player s_pl[MAX_MALLETS];
static Peb s_cpu_peb[MAX_MALLETS];
static int s_score[MAX_MALLETS], s_def_goal[MAX_MALLETS];
static GXColor s_side_col[MAX_MALLETS];
static char s_side_name[MAX_MALLETS][24];
static int s_serve_side, s_last_scorer;
static bool s_frenzy, s_overtime, s_time_up;
static bool s_ladder, s_built;
static int s_stage, s_stage0, s_beaten, s_base;
static int s_pause_at, s_pause_step, s_pause_n;
static float s_clock_at_pause;
static u32 s_upd_frame;
static int s_hold_side[MAX_PUCKS];
static float s_hold_t[MAX_PUCKS];
static int s_freeze;
static float s_shake, s_flash;
static V3 s_bump, s_bump_v;
static TimeOfDay s_prev_time;
static V2 s_trail[MAX_PUCKS][TRAIL];
static int s_trail_head;
static char s_ann[48];
static float s_ann_t;
static float s_rail_snd_t;
static Rec s_rec[REC_N];
static int s_rec_head, s_rec_count, s_rep_end, s_rep_n, s_goal_at;
static bool s_won, s_own_goal;
static Puck s_saved_puck[MAX_PUCKS];
static Mallet s_saved_mal[MAX_MALLETS];

// view in table-local space, so pointer picking never depends on the last frame's draw
typedef struct { V3 eye, target, fwd, right, up; float fovy, f, aspect; } View;
static View s_vplay, s_vdraw;

// fun metrics and robustness (autotest)
static int s_lead_changes, s_leader = -1, s_ngoals;
static float s_max_puck_speed;
static int s_fuzz;
static Rng s_fuzz_rng;
static int s_fuzz_mode[MAX_MALLETS];
static float s_fuzz_t[MAX_MALLETS];
static V2 s_fuzz_p[MAX_MALLETS];
static bool s_bot_offline[MAX_MALLETS];
static float s_prev_total, s_prev_clock;
static int s_prev_phase;
static int s_disc_at, s_disc_len;
static bool s_disc_auto_seen;
static int s_shot_first_goal;
static u32 s_tris_peak, s_draws_peak;
static int s_peb_shadow[MAX_MALLETS];

// ---------------------------------------------------------------- helpers

static bool bad_f(float f) {
    union { float f; u32 u; } v = {f};
    return (v.u & 0x7f800000u) == 0x7f800000u;
}

static void view_make(View* v, V3 eye, V3 target, float fovy) {
    v->eye = eye;
    v->target = target;
    v->fovy = fovy;
    v->fwd = v3_norm(v3_sub(target, eye));
    v->right = v3_norm(v3_cross(v->fwd, v3(0, 1, 0)));
    v->up = v3_cross(v->right, v->fwd);
    v->f = 1.0f / tanf(fovy * PI_F / 360.0f);
    v->aspect = UI_W / UI_H;
}
static bool view_project(const View* v, V3 p, float* ux, float* uy) {
    V3 d = v3_sub(p, v->eye);
    float z = v3_dot(d, v->fwd);
    if (z < 0.05f) return false;
    *ux = (0.5f + 0.5f * v->f / v->aspect * v3_dot(d, v->right) / z) * UI_W;
    *uy = (0.5f - 0.5f * v->f * v3_dot(d, v->up) / z) * UI_H;
    return true;
}
static V3 view_ray(const View* v, float ux, float uy) {
    float nx = ux / UI_W * 2 - 1, ny = 1 - uy / UI_H * 2;
    return v3_norm(v3_add(v->fwd, v3_add(v3_scale(v->right, nx * v->aspect / v->f), v3_scale(v->up, ny / v->f))));
}
// pointer -> point on the table surface
static V2 pick(float ux, float uy) {
    V3 d = view_ray(&s_vplay, ux, uy);
    if (d.y > -0.02f) d.y = -0.02f;
    float t = -s_vplay.eye.y / d.y;
    return v2(s_vplay.eye.x + d.x * t, s_vplay.eye.z + d.z * t);
}
static float pan_x(float x) { return clampf(x / (g_ph.t.xo + 0.3f), -1, 1) * 0.7f; }

static void announce(const char* s) {
    snprintf(s_ann, sizeof s_ann, "%s", s);
    s_ann_t = 0;
}

static void kick(float amount, int freeze) {
    s_bump_v = v3_add(s_bump_v, v3(0, -amount * 0.6f, -amount * 0.9f));
    s_shake = maxf(s_shake, amount);
    if (freeze > s_freeze) s_freeze = freeze;
}

static void rumble(int slot, int frames) {
    if (slot >= 0 && slot < s_n && s_pl[slot].human && !s_pl[slot].bot) input_rumble(s_pl[slot].pad, frames);
}

static const Peb* peb_of(int i) { return i < s_n ? &s_set.peb[i] : &s_cpu_peb[i]; }
static int win_target(void) { return s_ladder ? 3 : WIN_SCORE; }
static const Stage* stage(void) { return s_ladder ? &STAGES[s_stage] : NULL; }

// ---------------------------------------------------------------- setup

// a mallet parked where a puck is about to appear steps back; if its ground ends there, the
// puck moves instead
static V2 clear_spot(V2 at) {
    for (int i = 0; i < s_nmal; i++) {
        Mallet* m = &g_ph.mal[i];
        float R = m->r + PUCK_R + 0.01f;
        V2 d = v2_sub(m->p, at);
        if (v2_len(d) >= R) continue;
        V2 n = v2_len(d) > 1e-4f ? v2_norm(d) : v2_norm(v2_sub(zone_centroid(&m->zone), at));
        m->p = zone_clamp(&m->zone, v2_add(at, v2_scale(n, R)));
        m->v = v2(0, 0);
        d = v2_sub(at, m->p);
        if (v2_len(d) < R) at = v2_add(m->p, v2_scale(v2_norm(d), R));
        ai_reset_hand(i, m->p);
    }
    return at;
}

static void drop_puck(int i, V2 at, V2 v) {
    at = clear_spot(at);
    puck_place(i, at, v);
    for (int k = 0; k < TRAIL; k++) s_trail[i][k] = at;
    s_hold_side[i] = -1;
    s_hold_t[i] = 0;
    fx_burst(FX_PUFF, tbl_w(v3(at.x, 0.02f, at.z)), 6, 0.4f, rgba(240, 236, 226, 150), 0.12f);
}

// the dot in front of a side's own goal
static V2 dot_of(int side) { return v2_scale(g_ph.t.goal[s_def_goal[side]].c, 0.5f); }

// the side that conceded serves
static void serve(int side) {
    for (int i = 0; i < MAX_PUCKS; i++) g_ph.puck[i].live = g_ph.puck[i].sinking = false;
    drop_puck(0, dot_of(side), v2(0, 0));
    if (stage() && stage()->two) drop_puck(1, dot_of((side + 1) % s_nside), v2(0, 0));
    s_rec_count = 0;   // a replay never reaches back past a restart
    sfx_play(SFX_POP, 0.5f, 0.8f, pan_x(dot_of(side).x));
}

static void drop_frenzy(void) {
    // two more pucks drop near the centre, each sent toward a different goal
    for (int k = 1; k <= 2; k++) {
        V2 at = v2(k == 1 ? -0.18f : 0.18f, k == 1 ? -0.34f : 0.34f);
        V2 to = g_ph.t.goal[(k + s_play_frames) % g_ph.t.ngoal].c;
        drop_puck(k, at, v2_scale(v2_norm(v2_sub(to, at)), 0.4f));
    }
    sfx_play(SFX_BELL, 0.9f, 1.0f, 0);
    announce("Frenzy! Three pucks in play.");
    for (int i = 0; i < s_nmal; i++) rumble(i, 8);
}

// the cast member at k, or the next one along who is not already in one of the first n seats
static const Peb* cast_pick(int k, int n) {
    for (int i = 0; i < n; i++)
        if (!strcmp(peb_of(i)->name, peb_sample(k)->name)) k++, i = -1;
    return peb_sample(k);
}

static void zone_fix(Zone* z) {
    float a = 0;
    for (int i = 0; i < z->n; i++) a += v2_cross(z->v[i], z->v[(i + 1) % z->n]);
    if (a >= 0) return;
    for (int i = 0; i < z->n / 2; i++) {
        V2 t = z->v[i];
        z->v[i] = z->v[z->n - 1 - i];
        z->v[z->n - 1 - i] = t;
    }
}

static void zone_poly(Zone* z, const V2* v, int n) {
    z->n = n;
    for (int i = 0; i < n; i++) z->v[i] = v[i];
    zone_fix(z);
}

// each mallet's ground: halves for 1v1, back and front quarters for 2v2, wedges for the square
static void make_zone(int i, Zone* z) {
    float ts = HL * TEAM_SPLIT;
    int side = s_pl[i].side;
    float sx = side == 0 ? -1.0f : 1.0f;
    if (g_mode == MODE_DUEL) {
        zone_rect(z, sx < 0 ? -HL : 0, -HW, sx < 0 ? 0 : HL, HW);
    } else if (g_mode == MODE_TEAMS) {
        bool back = i < 2;
        float a = back ? HL : ts, b = back ? ts : 0;
        zone_rect(z, sx < 0 ? -a : b, -HW, sx < 0 ? -b : a, HW);
    } else {
        V2 O = v2(0, 0), fl = v2(-HL, -HW), fr = v2(HL, -HW), nr = v2(HL, HW), nl = v2(-HL, HW), nm = v2(0, HW);
        bool four = s_nmal >= 4;
        V2 p[4];
        if (side == 0) {
            p[0] = fl, p[1] = O, p[2] = four ? nl : nm, p[3] = nl;
            zone_poly(z, p, four ? 3 : 4);
        } else if (side == 1) {
            p[0] = fr, p[1] = nr, p[2] = four ? O : nm, p[3] = O;
            zone_poly(z, p, four ? 3 : 4);
        } else if (side == 2) {
            p[0] = fl, p[1] = fr, p[2] = O;
            zone_poly(z, p, 3);
        } else {
            p[0] = nr, p[1] = nl, p[2] = O;
            zone_poly(z, p, 3);
        }
    }
    zone_fix(z);
    zone_inset(z, g_ph.mal[i].r);
}

static void stand_spot(int i, V3* at, float* yaw);

// lays out a match for a mode (and the current ladder stage): table, mallets, cpus, art. runs
// again when the ladder moves on or the players pick free-for-all
static void build_match(int mode) {
    test_exempt_frame();
    if (s_built) {
        art_free();
        scene_free();
    }
    const MatchSetup* setup = &s_set;
    const Stage* st = stage();
    g_mode = mode;
    s_nmal = mode == MODE_DUEL ? 2 : mode == MODE_TEAMS ? 4 : s_n;
    s_nside = mode == MODE_FFA ? s_n : 2;
    s_win = test_get_int("win", win_target());
    g_cam_k = mode == MODE_FFA ? 1.16f : 1.0f;
    g_puck_max = st && st->fast ? 10.0f : 8.0f;
    g_glide = st && st->fast ? 0.05f : 0.10f;
    if (mode == MODE_FFA) table_build(&g_ph.t, SQUARE_H, SQUARE_H, s_nmal >= 4 ? 15 : 7, 0.40f);
    else table_build(&g_ph.t, RECT_HL, RECT_HW, 3, st && st->narrow ? 0.24f : 0.33f);
    if (st) {
        Table* T = &g_ph.t;
        if (st->bumpers == 2)
            for (int k = -1; k <= 1; k += 2) T->bump[T->nbump++] = (Bumper){v2(0, k * 0.42f), 0.055f};
        if (st->bumpers == 4)
            for (int a = -1; a <= 1; a += 2)
                for (int b = -1; b <= 1; b += 2) T->bump[T->nbump++] = (Bumper){v2(a * 0.62f, b * 0.36f), 0.05f};
        if (st->gate)
            for (int k = -1; k <= 1; k++) T->bump[T->nbump++] = (Bumper){v2(0, k * 0.09f), 0.045f};
    }
    for (int s = 0; s < s_nside; s++) s_def_goal[s] = g_ph.t.side_goal[s];
    g_ph.nmal = s_nmal;
    phys_reset();
    int bot_skill = test_get_int("bot_skill", 1);
    GXColor cols[MAX_MALLETS];
    for (int i = 0; i < s_nmal; i++) {
        Player* P = &s_pl[i];
        P->side = mode == MODE_TEAMS ? (i & 1) : i;
        P->stand = mode == MODE_TEAMS && i >= 2 ? 2 : i;
        P->human = i < s_n && setup->human[i];
        P->bot = P->human && test_active();
        P->pad = i < s_n ? setup->pad[i] : 0;
        P->style = st && i == 1 ? st->style : (int)((setup->seed + i * 3) % ST_COUNT);
        P->skill = P->human ? bot_skill : st && i == 1 ? st->skill : setup->cpu_skill;
        if (i >= s_n) s_cpu_peb[i] = *cast_pick(s_base + 11 + (st ? s_stage * 3 : 0), s_n);
        cols[i] = color_scale(PLAYER_COLORS[i], 0.86f);
        Mallet* m = &g_ph.mal[i];
        memset(m, 0, sizeof *m);
        m->r = st && st->small && i == 0 ? 0.095f : MALLET_R;
        make_zone(i, &m->zone);
        V2 gc = g_ph.t.goal[s_def_goal[P->side]].c;
        m->p = m->target = zone_clamp(&m->zone, v2_lerp(gc, zone_centroid(&m->zone), i >= 2 && mode == MODE_TEAMS ? 1.0f : 0.6f));
        P->aim = m->p;
        P->mood_t = 0;
        pose_reset(&P->pose);
        if (P->bot) {
            sim_connect(P->pad, true);
            sim_hold(P->pad, 0);
        }
    }
    Peb who[MAX_MALLETS];
    for (int i = 0; i < s_nmal; i++) {
        stand_spot(i, &s_pl[i].at, &s_pl[i].yaw);
        who[i] = *peb_of(i);
    }
    world_life_players(who, s_nmal);
    for (int s = 0; s < s_nside; s++) {
        s_side_col[s] = PLAYER_COLORS[s];
        if (mode == MODE_TEAMS) snprintf(s_side_name[s], sizeof s_side_name[s], "%.10s & %.10s", peb_of(s)->name, peb_of(s + 2)->name);
        else snprintf(s_side_name[s], sizeof s_side_name[s], "%s", peb_of(s)->name);
    }
    for (int i = 0; i < s_nmal; i++) {
        int mask = 0;
        for (int g = 0; g < g_ph.t.ngoal; g++)
            if (g != s_def_goal[s_pl[i].side]) mask |= 1 << g;
        ai_init(i, s_def_goal[s_pl[i].side], mask, s_pl[i].skill, s_pl[i].style, setup->seed + 101 + i + (st ? s_stage * 13 : 0));
    }
    memset(g_hist, 0, sizeof g_hist);
    g_hist_head = 0;
    art_init(cols, s_nmal);
    const Peb* fans[N_FANS];
    for (int i = 0; i < N_FANS; i++) fans[i] = cast_pick(s_base + 23 + i * 5, s_nmal);
    scene_init(setup->seed, fans);
    view_make(&s_vplay, cam_eye(), CAM_TGT, CAM_FOV);
    s_vdraw = s_vplay;
    for (int i = 0; i < s_nmal; i++)
        if (s_pl[i].bot) {
            float x, y;
            if (view_project(&s_vplay, v2_to3(g_ph.mal[i].p, 0), &x, &y)) sim_point(s_pl[i].pad, x, y);
        }
    memset(s_score, 0, sizeof s_score);
    s_clock = 0;
    s_frenzy = s_overtime = s_time_up = s_won = s_own_goal = false;
    s_rec_count = s_rec_head = 0;
    s_last_scorer = -1;
    s_serve_side = (int)((setup->seed + (st ? s_stage : 0)) % (u32)s_nside);
    serve(s_serve_side);
    s_built = true;
}

static void stage_begin(int n) {
    s_stage = n;
    build_match(MODE_DUEL);
    s_phase = PH_INTRO;
    s_pt = 0;
    test_log("puck ladder: stage %d %s vs %s (%s, skill %d)", n + 1, STAGES[n].name, peb_of(1)->name, STYLE_NAME[STAGES[n].style], STAGES[n].skill);
}

static void init(const MatchSetup* setup) {
    test_exempt_frame();
    s_set = *setup;
    s_n = clampi(setup->count, 1, MAX_PLAYERS);
    s_rng.s = setup->seed * 747796405u + 2891336453u;
    s_phase = PH_INTRO;
    s_pt = s_clock = s_time_total = 0;
    s_play_frames = 0;
    memset(s_pl, 0, sizeof s_pl);
    memset(s_score, 0, sizeof s_score);
    s_frenzy = s_overtime = s_time_up = false;
    s_freeze = 0;
    s_shake = s_flash = 0;
    s_bump = s_bump_v = v3(0, 0, 0);
    s_ann[0] = 0;
    s_ann_t = 99;
    s_rail_snd_t = 0;
    s_lead_changes = 0;
    s_leader = -1;
    s_ngoals = 0;
    s_max_puck_speed = 0;
    s_tris_peak = s_draws_peak = 0;
    s_last_scorer = -1;
    s_rec_head = s_rec_count = 0;
    s_fuzz = test_get_int("fuzz", 0);
    s_fuzz_rng.s = setup->seed * 2246822519u + 3266489917u;
    memset(s_fuzz_mode, 0, sizeof s_fuzz_mode);
    memset(s_fuzz_t, 0, sizeof s_fuzz_t);
    memset(s_bot_offline, 0, sizeof s_bot_offline);
    s_prev_total = -1;
    s_prev_clock = 0;
    s_prev_phase = -1;
    s_disc_at = test_get_int("disconnect_at", 0);
    s_disc_len = test_get_int("disconnect_for", 300);
    s_disc_auto_seen = false;
    s_shot_first_goal = -1;

    s_pause_at = test_get_int("pause_at", 0);
    s_pause_step = s_pause_n = 0;
    s_prev_time = world_time();
    world_set_time(TIME_DAY);
    audio_ambience(AMB_PIER, false);
    audio_ambience_volume(0.6f);
    V3 spot = world_spot(SPOT_PIER_END);
    // the table runs along the pier on the south half of the end deck. the camera stands on the
    // north side looking south, so the deck, the pier rail and open sea sit beyond the far rail
    mtx_trs(g_tbl, v3(spot.x, spot.y + TABLE_H, spot.z + 3.35f), PI_F, v3(1, 1, 1));
    world_life_focus(tbl_w(v3(0, -TABLE_H, 0)), 3.5f);
    int cast = peb_sample_count();
    s_base = (int)(setup->seed % (u32)(cast > 0 ? cast : 1));
    s_built = false;
    s_beaten = 0;
    s_ladder = s_n == 1 && test_get_int("ladder", 1) != 0;
    if (s_ladder) {
        s_stage0 = clampi(test_get_int("stage", 1) - 1, 0, N_STAGES - 1);
        stage_begin(s_stage0);
    } else {
        // four players chose teams or free-for-all on the intro card; three always play free-for-all
        bool ffa = s_n == 3 || (s_n == 4 && (setup->variant == 1 || test_get_int("ffa", 0)));
        build_match(s_n <= 2 ? MODE_DUEL : ffa ? MODE_FFA : MODE_TEAMS);
    }
    test_log("puck: %d players, mode %s, %d mallets, cpu skill %d, seed %u%s", s_n, g_mode == MODE_DUEL ? "duel" : g_mode == MODE_TEAMS ? "teams" : "ffa",
             s_nmal, setup->cpu_skill, (unsigned)setup->seed, s_ladder ? ", ladder" : "");
}

// ---------------------------------------------------------------- input

static void watch_remote(int i) {
    Player* P = &s_pl[i];
    if (!P->human) return;
    bool lost = !g_pad[P->pad].connected;
    P->lost_t = lost ? P->lost_t + DT : 0;
    char msg[48];
    if (!P->autop && P->lost_t > 0.5f) {
        P->autop = true;
        ai_reset_hand(i, g_ph.mal[i].p);
        snprintf(msg, sizeof msg, "P%d disconnected. CPU is covering.", i + 1);
        announce(msg);
    } else if (P->autop && !lost) {
        P->autop = false;
        snprintf(msg, sizeof msg, "P%d reconnected", i + 1);
        announce(msg);
    }
    if (P->autop && s_phase == PH_PLAY) P->auto_time += DT;
}

// chaos on top of the bot: pointer teleports past the screen edges, button mashing, pad drops
static void fuzz_input(int i, float* x, float* y, u32* btn) {
    Rng* r = &s_fuzz_rng;
    s_fuzz_t[i] -= DT;
    if (s_fuzz_t[i] <= 0) {
        if (s_fuzz_mode[i] == 4) {
            sim_connect(s_pl[i].pad, true);
            s_bot_offline[i] = false;
        }
        s_fuzz_mode[i] = rng_int(r, 10) == 0 ? 4 : rng_int(r, 4);
        s_fuzz_t[i] = rng_range(r, 0.6f, 2.5f);
        s_fuzz_p[i] = v2(*x, *y);
        if (s_fuzz_mode[i] == 4) {
            sim_hold(s_pl[i].pad, 0);
            sim_connect(s_pl[i].pad, false);
            s_bot_offline[i] = true;
        }
    }
    switch (s_fuzz_mode[i]) {
        case 1:
            if (rng_f(r) < 0.2f) s_fuzz_p[i] = v2(rng_range(r, -120, UI_W + 120), rng_range(r, -120, UI_H + 120));
            *x = s_fuzz_p[i].x;
            *y = s_fuzz_p[i].z;
            break;
        case 2: *btn = (rng_f(r) < 0.5f ? BTN_A : 0) | (rng_f(r) < 0.3f ? BTN_B : 0); break;
        case 3:
            // snap across the whole screen every frame
            *x = (s_play_frames & 1) ? -50 : UI_W + 50;
            *y = rng_range(r, 0, UI_H);
            break;
        default: break;
    }
}

static void bot_drive(int i, AiOut o) {
    Player* P = &s_pl[i];
    float x, y;
    if (!view_project(&s_vplay, v2_to3(o.target, 0), &x, &y)) return;
    u32 btn = (o.heavy ? BTN_A : 0) | (o.lunge ? BTN_B : 0);
    if (s_fuzz && s_phase == PH_PLAY) fuzz_input(i, &x, &y, &btn);
    if (i == 0 && s_pause_step == 1) {
        // pause mid-rally: the next input poll sees + go down and the runner freezes the match
        btn |= BTN_PLUS;
        s_pause_step = 2;
        s_pause_n = 0;
        s_clock_at_pause = s_clock;
    }
    if (s_bot_offline[i]) return;
    sim_point(P->pad, x, y);
    sim_hold(P->pad, btn);
}

static void control(int i) {
    Player* P = &s_pl[i];
    Mallet* m = &g_ph.mal[i];
    watch_remote(i);
    bool cpu = !P->human || P->autop;
    AiOut o = {m->p, false, false};
    if (cpu || P->bot) o = ai_update(i);
    if (P->bot && !P->autop) bot_drive(i, o);
    // a mallet follows its player whenever the table is in view; only strikes wait for play
    bool live = s_phase == PH_PLAY || s_phase == PH_SERVE, follow = live || (s_phase == PH_INTRO && !cpu) || (s_phase == PH_GOAL && !s_won);
    bool lunge_now = false;
    if (cpu) {
        P->aim = o.target;
        P->a_held = o.heavy;
        lunge_now = o.lunge;
    } else {
        const Pad* pad = &g_pad[P->pad];
        P->aim = pick(pad->px, pad->py);
        P->a_held = (pad->held & BTN_A) != 0;
        lunge_now = (pad->down & BTN_B) != 0;
    }
    if (!live) {
        P->a_held = false;
        lunge_now = false;
    }
    m->target = follow ? P->aim : m->p;
    if (P->a_held && !m->heavy) {
        sfx_play(SFX_PLANT, 0.45f, 1.0f, pan_x(m->p.x));
        rumble(i, 2);
        P->heavies++;
    }
    m->heavy = P->a_held;
    if (lunge_now && m->lunge_cd <= 0 && s_phase == PH_PLAY) {
        V2 d = v2_sub(zone_clamp(&m->zone, P->aim), m->p);
        if (v2_len(d) < 0.02f) d = v2_scale(g_ph.t.goal[s_def_goal[P->side]].out, -1);
        m->lunge_dir = v2_norm(d);
        m->lunge_t = LUNGE_T;
        m->lunge_cd = LUNGE_CD;
        m->heavy = false;
        P->lunges++;
        rumble(i, 4);
        sfx_play(SFX_LUNGE, 0.55f, 1.0f, pan_x(m->p.x));
    }
}

// ---------------------------------------------------------------- events -> juice

static void handle_events(void) {
    for (int k = 0; k < g_ph.nev; k++) {
        Event* e = &g_ph.ev[k];
        float pan = pan_x(e->at.x);
        switch (e->kind) {
            case EV_MALLET: {
                Mallet* m = &g_ph.mal[(int)e->slot];
                if (e->speed > 0.25f && m->hit_cd <= 0) {
                    float k2 = saturate(e->speed / 6.0f);
                    sfx_play(SFX_CLACK, 0.35f + 0.6f * k2, 0.9f + 0.25f * k2, pan);
                    m->hit_cd = 0.06f;
                }
                if (e->speed > 3.0f) {
                    art_sparks(e->at, 5, 1.6f, rgb(255, 236, 190));
                    kick(0.15f + 0.1f * saturate((e->speed - 3) / 4), e->speed > 5.5f ? 3 : 0);
                }
                rumble(e->slot, e->speed > 3.0f ? 6 : 3);
                s_pl[(int)e->slot].hits++;
                break;
            }
            case EV_RAIL:
            case EV_POST:
                if (e->speed > 0.4f && s_rail_snd_t <= 0) {
                    float k2 = saturate(e->speed / 6.0f);
                    sfx_play(SFX_RAIL_TING, 0.3f + 0.55f * k2, (e->kind == EV_POST ? 1.15f : 1.0f) + 0.15f * k2, pan);
                    s_rail_snd_t = 0.05f;
                }
                if (e->speed > 3.5f) art_sparks(e->at, 4 + (int)(e->speed), 1.2f + e->speed * 0.25f, rgb(255, 210, 120));
                // off the post at speed: the onlookers draw breath
                if (e->kind == EV_POST && e->speed > 3.0f) {
                    world_life_react(LIFE_GASP);
                    sfx_play(SFX_GASP, 0.35f, 1.0f, 0);
                }
                break;
            case EV_PUCK: sfx_play(SFX_CLACK, 0.45f, 1.3f, pan); break;
            case EV_SQUEEZE: sfx_play(SFX_POP, 0.35f, 1.4f, pan); break;
            default: break;
        }
    }
}

static int leader_side(void) {
    int best = -1, top = -1;
    bool tie = false;
    for (int s = 0; s < s_nside; s++) {
        if (s_score[s] > top) top = s_score[s], best = s, tie = false;
        else if (s_score[s] == top) tie = true;
    }
    return tie ? -1 : best;
}

static void after_match(void);

// the winning goal again at half speed: the run-up, the drop and the first of the celebration
static void start_replay(void) {
    memcpy(s_saved_puck, g_ph.puck, sizeof s_saved_puck);
    memcpy(s_saved_mal, g_ph.mal, sizeof s_saved_mal);
    s_rep_end = s_rec_head;
    s_rep_n = s_rec_count < REPLAY_FR ? s_rec_count : REPLAY_FR;
    s_pt = 0;
    if (s_rep_n >= REPLAY_FR / 2) s_phase = PH_REPLAY;
    else after_match();
}

// a goal belongs to the last rival who played the puck, even when the guard helps it in; -1 if none did
static int shooter(const Puck* P, int conceder) {
    if (P->last_touch >= 0 && s_pl[P->last_touch].side != conceder) return P->last_touch;
    if (P->rival_touch >= 0 && s_pl[P->rival_touch].side != conceder) return P->rival_touch;
    return -1;
}

static void goal_scored(const Event* e) {
    int conceder = g_ph.t.goal[(int)e->goal].side;
    int slot = shooter(&g_ph.puck[(int)e->puck], conceder);
    int scorer = g_mode != MODE_FFA ? 1 - conceder : slot >= 0 ? s_pl[slot].side : -1;
    if (slot >= 0) s_pl[slot].goals++;
    else if (e->slot >= 0) s_pl[(int)e->slot].own_goals++;
    if (scorer >= 0) s_score[scorer]++;
    s_own_goal = slot < 0;
    s_goal_at = e->goal;
    s_ngoals++;
    s_last_scorer = scorer;
    s_serve_side = conceder;
    V3 at = tbl_w(v3(e->at.x, 0.02f, e->at.z));
    sfx_play(SFX_GOAL_HORN, 0.75f, 1.0f, pan_x(e->at.x));
    sfx_play(scorer >= 0 ? SFX_APPLAUSE : SFX_GASP, 0.6f, 1.0f, 0);
    art_sparks(e->at, 18, 2.2f, rgb(255, 220, 140));
    fx_burst(FX_PUFF, at, 6, 0.5f, rgba(250, 244, 230, 160), 0.15f);
    kick(0.6f, 5);
    s_flash = 0.5f;
    scene_cheer(2.2f);
    world_life_react(scorer >= 0 ? LIFE_CHEER : LIFE_GASP);
    for (int i = 0; i < s_nmal; i++) {
        Player* P = &s_pl[i];
        bool win = P->side == scorer, lose = P->side == conceder;
        if (!win && !lose) continue;
        P->mood_t = GOAL_TIME;
        P->mood = win ? PEB_CHEER : PEB_SAD;
        P->face = win ? FACE_GRIN : FACE_SAD;
        if (win) rumble(i, 14);
    }
    int lead = leader_side();
    if (lead >= 0) {
        if (s_leader >= 0 && lead != s_leader) s_lead_changes++;
        s_leader = lead;
    }
    test_log("puck goal: side %d concedes, side %d scores (%d %d %d %d) at %.1fs, shot by slot %d, speed %.2f", conceder, scorer, s_score[0],
             s_score[1], s_score[2], s_score[3], s_clock, slot, e->speed);
    if (s_shot_first_goal < 0) s_shot_first_goal = 20;
}

static int pucks_live(void) {
    int n = 0;
    for (int i = 0; i < MAX_PUCKS; i++) n += g_ph.puck[i].live;
    return n;
}

// counts every goal of this step before deciding what they mean: two pucks can drop together
static void count_goals(void) {
    if (s_phase != PH_PLAY && s_phase != PH_SERVE) return;
    int n = s_ngoals;
    for (int k = 0; k < g_ph.nev; k++)
        if (g_ph.ev[k].kind == EV_GOAL) goal_scored(&g_ph.ev[k]);
    if (s_ngoals == n) return;
    int lead = leader_side();
    s_won = lead >= 0 && (s_score[lead] >= s_win || s_overtime);
    // one goal from the win
    for (int s = 0; s < s_nside && !s_won; s++) if (s_score[s] == s_win - 1) music_set_layer(0.8f);
    if (!s_won && pucks_live()) {
        if (s_last_scorer < 0) announce("Own goal. No point.");
        return;
    }
    s_phase = PH_GOAL;
    s_pt = 0;
}

static void update_pucks_visual(void) {
    for (int i = 0; i < MAX_PUCKS; i++) {
        Puck* P = &g_ph.puck[i];
        if (P->sinking) {
            P->vy -= 9.8f * DT * 0.6f;
            P->y += P->vy * DT;
            const Goal* G = &g_ph.t.goal[P->goal];
            P->p = v2_add(P->p, v2_scale(G->out, 0.25f * DT));
            float d = v2_dot(v2_sub(P->p, G->c), G->out), lim = POCKET_D - PUCK_R - 0.01f;
            if (d > lim) P->p = v2_sub(P->p, v2_scale(G->out, d - lim));
            if (P->y < -0.16f) {
                P->y = -0.16f;
                if (P->vy < -0.3f) sfx_play(SFX_THUNK, 0.6f, 1.0f, pan_x(P->p.x));
                P->vy = 0;
            }
        }
        if (P->live) {
            float sp = v2_len(P->v);
            if (sp > s_max_puck_speed) s_max_puck_speed = sp;
        }
    }
    for (int i = 0; i < MAX_PUCKS; i++) s_trail[i][s_trail_head] = g_ph.puck[i].p;
    s_trail_head = (s_trail_head + 1) % TRAIL;
}

static int region_of(V2 p) {
    for (int i = 0; i < s_nmal; i++)
        if (zone_contains(&g_ph.mal[i].zone, p, MALLET_R)) return s_pl[i].side;
    return -1;
}

// shot clock: a puck kept on one side's ground too long goes over to the next side
static void shot_clock(void) {
    if (s_frenzy) return;
    for (int i = 0; i < MAX_PUCKS; i++) {
        Puck* P = &g_ph.puck[i];
        int side = P->live ? region_of(P->p) : -1;
        if (side != s_hold_side[i]) s_hold_side[i] = side, s_hold_t[i] = 0;
        if (side < 0) continue;
        float before = s_hold_t[i];
        s_hold_t[i] += DT;
        if (s_hold_t[i] > SHOT_CLOCK - 3 && floorf(before) != floorf(s_hold_t[i])) sfx_play(SFX_TICK, 0.5f, 1.2f, pan_x(P->p.x));
        if (s_hold_t[i] <= SHOT_CLOCK) continue;
        int to = (side + 1) % s_nside;
        char msg[48];
        snprintf(msg, sizeof msg, "Shot clock: puck to %s", s_side_name[to]);
        announce(msg);
        sfx_play(SFX_WHISTLE, 0.6f, 1.2f, 0);
        drop_puck(i, dot_of(to), v2(0, 0));
        s_rec_count = 0;
        test_log("puck shot clock: side %d held too long", side);
    }
}

// ---------------------------------------------------------------- replay

static void record(void) {
    Rec* r = &s_rec[s_rec_head];
    r->live = r->sink = 0;
    for (int i = 0; i < MAX_PUCKS; i++) {
        Puck* P = &g_ph.puck[i];
        r->pp[i] = P->p;
        r->py[i] = P->y;
        r->pa[i] = P->ang;
        if (P->live) r->live |= (u8)(1 << i);
        if (P->sinking) r->sink |= (u8)(1 << i);
    }
    for (int i = 0; i < s_nmal; i++) r->mp[i] = g_ph.mal[i].p;
    s_rec_head = (s_rec_head + 1) % REC_N;
    if (s_rec_count < REC_N) s_rec_count++;
}

static float replay_time(void) { return s_rep_n / REPLAY_RATE; }
static bool replay_scored(void) { return s_pt >= replay_time() - WIN_HOLD * 60 / REPLAY_RATE; }
static const Rec* rec_at(int f) { return &s_rec[(s_rep_end - s_rep_n + clampi(f, 0, s_rep_n - 1) + REC_N * 2) % REC_N]; }

static void replay_apply(void) {
    float f = s_pt * REPLAY_RATE;
    int k = (int)f;
    const Rec *a = rec_at(k), *b = rec_at(k + 1);
    f -= k;
    for (int i = 0; i < MAX_PUCKS; i++) {
        Puck* P = &g_ph.puck[i];
        P->live = (a->live >> i) & 1;
        P->sinking = (a->sink >> i) & 1;
        // half speed falls between recorded frames, except across a puck appearing
        float u = ((a->live | a->sink) & (b->live | b->sink)) >> i & 1 ? f : 0;
        P->p = v2_lerp(a->pp[i], b->pp[i], u);
        P->y = lerpf(a->py[i], b->py[i], u);
        P->ang = lerpf(a->pa[i], b->pa[i], u);
    }
    for (int i = 0; i < s_nmal; i++) g_ph.mal[i].p = v2_lerp(a->mp[i], b->mp[i], f);
}

// ---------------------------------------------------------------- pebs

// where a player stands: along their side of the table, following their mallet within limits
static void stand_spot(int i, V3* at, float* yaw) {
    Player* P = &s_pl[i];
    V2 t, o;
    float H, L;
    table_side(P->stand, &t, &o, &H, &L);
    float O = (P->stand < 2 ? g_ph.t.xo : g_ph.t.zo) + 0.36f;
    float a = v2_dot(g_ph.mal[i].p, t) * 0.7f, lo = -0.65f, hi = 0.0f;
    if (P->stand == 2) {
        // forwards on the far side keep behind their own zone; the square's far player roams
        if (g_mode == MODE_TEAMS) lo = P->side == 0 ? -0.95f : 0.38f, hi = P->side == 0 ? -0.38f : 0.95f;
        else lo = -0.6f, hi = 0.6f;
    } else if (P->stand == 3) {
        lo = 0.55f, hi = 0.95f;   // beside their goal, clear of the camera's view of it
    }
    a = clampf(a, lo, hi);
    V2 p = v2_add(v2_scale(t, a), v2_scale(o, O));
    if (P->stand == 3) {
        // the near player would stand between the camera and their own goal: take the corner
        p = v2(g_ph.t.xo + 0.3f, g_ph.t.zo - 0.15f + clampf(g_ph.mal[i].p.z * 0.2f, -0.2f, 0.1f));
        *at = v3(p.x, -TABLE_H, p.z);
        *yaw = atan2f(-p.x, -p.z);
        return;
    }
    *at = v3(p.x, -TABLE_H, p.z);
    *yaw = atan2f(-o.x, -o.z);
}

// a point in table space as a hand target: the character's own frame, tilted with the spine
static V3 to_body(const Player* P, V3 q, float hip, float pitch) {
    V3 d = v3_scale(v3_sub(q, P->at), 1.0f / PEB_SCALE);
    float c = cosf(P->yaw), s = sinf(P->yaw), z = d.x * s + d.z * c, y = d.y - hip, cp = cosf(pitch), sp = sinf(pitch);
    return v3(d.x * c - d.z * s, y * cp + z * sp, z * cp - y * sp);
}

// the cue runs from the mallet to the right hand, the left hand further up it. let go of, it rests on the rail
static void hold_cue(int i, bool hands) {
    Player* P = &s_pl[i];
    const Mallet* m = &g_ph.mal[i];
    P->grip = approach(P->grip, hands, 9.0f);
    V3 knob = v3(m->p.x, KNOB_Y * m->r / MALLET_R, m->p.z);
    V2 d = v2_sub(v2(P->at.x - cosf(P->yaw) * 0.06f, P->at.z + sinf(P->yaw) * 0.06f), m->p);
    float len = v2_len(d) - 0.13f;
    d = v2_norm(d);
    float rail = minf(fabsf(d.x) > 1e-4f ? (g_ph.t.xo - (d.x > 0 ? m->p.x : -m->p.x)) / fabsf(d.x) : 9,
                      fabsf(d.z) > 1e-4f ? (g_ph.t.zo - (d.z > 0 ? m->p.z : -m->p.z)) / fabsf(d.z) : 9);
    V3 dir = v3(d.x, (lerpf(RAIL_H + 0.018f, 0.135f, P->grip) - knob.y) / maxf(rail, 0.2f), d.z);
    art_cue(i, knob, v3_add(knob, v3_scale(dir, lerpf(rail + 0.08f, len, P->grip))));
    float hip = peb_hip_height(peb_of(i)), pitch = P->pose.lean - 0.03f;
    for (int h = 0; h < 2; h++) {
        // every stance sways and twists a little: aim off by what the last frame missed by
        V3 want = v3_add(knob, v3_scale(dir, len - (h ? 0.25f : 0.04f))), got;
        if (P->pose.hand_w[h] > 0.99f && peb_hand_world(peb_of(i), tbl_w(P->at), h, &got)) {
            P->miss[h] = v3_add(P->miss[h], v3_scale(v3_sub(P->hand[h], tbl_l(got)), 0.3f));
            float l = v3_len(P->miss[h]);
            if (l > 0.09f) P->miss[h] = v3_scale(P->miss[h], 0.09f / l);
        }
        P->hand[h] = want;
        P->pose.hand_at[h] = to_body(P, v3_add(want, P->miss[h]), hip, pitch);
        P->pose.hand_w[h] = smoothstep(0.35f, 0.9f, P->grip);
    }
}

static void pebs_update(void) {
    for (int i = 0; i < s_nmal; i++) {
        Player* P = &s_pl[i];
        Mallet* m = &g_ph.mal[i];
        V3 goal;
        float base_yaw;
        stand_spot(i, &goal, &base_yaw);
        if (s_phase == PH_INTRO && s_pt < DT * 1.5f) P->at = goal, P->yaw = base_yaw, P->grip = 1;
        float moved = v3_len(v3_sub(goal, P->at));
        P->at = v3_lerp(P->at, goal, 1 - expf(-6.0f * DT));
        PebAnim a = moved > 0.06f ? PEB_WALK : PEB_IDLE;
        PebFace face = FACE_DETERMINED;
        // nobody reacts to a goal the replay has not shown yet
        bool mood = P->mood_t > 0 && (s_phase != PH_REPLAY || replay_scored());
        if (s_phase != PH_REPLAY || mood) P->mood_t -= DT;
        if (mood) {
            a = P->mood;
            face = P->face;
        }
        if (s_phase == PH_TALLY || s_phase == PH_FINISH) {
            int lead = leader_side();
            a = lead < 0 ? PEB_IDLE : P->side == lead ? PEB_CELEBRATE : PEB_SAD;
            face = lead < 0 ? FACE_AUTO : P->side == lead ? FACE_GRIN : FACE_SAD;
        }
        if (a != P->pose.anim) {
            P->pose.anim = a;
            P->pose.t = 0;
        }
        P->pose.t += DT;
        P->pose.speed = moved * 6;
        P->pose.face = face;
        // playing: turned side-on to the cue, leaning further the longer the reach
        bool playing = a == PEB_IDLE || a == PEB_WALK;
        V2 reach = v2_sub(m->p, v2(P->at.x, P->at.z));
        float lean = playing ? 0.12f + 0.2f * saturate((v2_len(reach) - 0.7f) / 1.1f) + (m->heavy ? 0.1f : 0) + (m->lunge_t > 0 ? 0.15f : 0) : 0;
        P->pose.lean = approach(P->pose.lean, lean, 10.0f);
        float look = atan2f(reach.x, reach.z) - 0.35f * P->grip;
        P->yaw = approach_angle(P->yaw, base_yaw + clampf(wrap_pi(look - base_yaw), -0.8f, 0.6f), 8.0f);
        hold_cue(i, playing);
    }
    scene_update(s_phase == PH_TALLY);
}

// ---------------------------------------------------------------- autotest

static void log_summary(void) {
    test_exempt_frame();
    for (int i = 0; i < s_nmal; i++) {
        Player* P = &s_pl[i];
        test_log("puck stats slot %d %s skill=%d style=%s side=%d: side_score=%d hits=%d goals=%d own=%d lunges=%d heavies=%d auto=%.1fs", i,
                 P->human ? "human" : "cpu", P->skill, STYLE_NAME[P->style], P->side, s_score[P->side], P->hits, P->goals, P->own_goals,
                 P->lunges, P->heavies, P->auto_time);
    }
    int first = -1, second = -1;
    for (int s = 0; s < s_nside; s++)
        if (first < 0 || s_score[s] > s_score[first]) first = s;
    for (int s = 0; s < s_nside; s++)
        if (s != first && (second < 0 || s_score[s] > s_score[second])) second = s;
    test_log("puck fun: mode=%d scores=%d,%d,%d,%d margin=%d lead_changes=%d goals=%d max_puck_speed=%.2f iter_cap_hits=%d ev_dropped=%d play_s=%.1f "
             "overtime=%d",
             g_mode, s_score[0], s_score[1], s_score[2], s_score[3], second >= 0 ? s_score[first] - s_score[second] : 0, s_lead_changes, s_ngoals,
             s_max_puck_speed, g_ph.iter_cap_hits, g_ph.ev_dropped, s_play_frames / 60.0f, s_overtime);
    test_log("puck budget: tris_peak=%u draws_peak=%u", (unsigned)s_tris_peak, (unsigned)s_draws_peak);
    if (s_pause_at > 0) test_expect(s_pause_step == 4, "pause script stopped at step %d", s_pause_step);
    if (s_ladder) test_log("puck ladder result: beaten=%d reached=%d", s_beaten, s_stage + 1);
    if (s_disc_at > 0)
        test_expect(s_disc_auto_seen && !s_pl[0].autop, "disconnect: cpu cover %s, back in control %s", s_disc_auto_seen ? "ok" : "missing",
                    s_pl[0].autop ? "no" : "yes");
}

// runs from draw, which keeps going while the runner has the match paused
static void pause_script_draw(void) {
    if (s_pause_step != 2 || gfx_frame_count() == s_upd_frame) return;
    s_pause_n++;
    if (s_pause_n == 3) test_shot("paused");
    if (s_pause_n == 40) sim_hold(s_pl[0].pad, 0);
    if (s_pause_n == 42) {
        sim_hold(s_pl[0].pad, BTN_PLUS);
        s_pause_step = 3;
    }
}

static void scripts_update(void) {
    if (!test_active()) return;
    Player* P = &s_pl[0];
    if (s_pause_at > 0 && P->bot && s_phase == PH_PLAY) {
        if (s_pause_step == 0 && s_play_frames >= s_pause_at) s_pause_step = 1;
        if (s_pause_step == 3) {
            test_expect(fabsf(s_clock - s_clock_at_pause) < 2.5f * DT, "clock moved while paused (%.3f -> %.3f)", s_clock_at_pause, s_clock);
            test_log("puck pause: resumed at clock %.2f", s_clock);
            s_pause_step = 4;
        }
    }
    if (s_phase != PH_PLAY) return;
    if (s_disc_at > 0 && P->human) {
        if (s_play_frames == s_disc_at) {
            sim_hold(P->pad, 0);
            sim_connect(P->pad, false);
            s_bot_offline[0] = true;
            test_log("puck disconnect: pad %d dropped", P->pad);
        }
        if (s_play_frames == s_disc_at + 60) test_shot("disconnected_cpu_covering");
        if (s_play_frames == s_disc_at + s_disc_len) {
            sim_connect(P->pad, true);
            s_bot_offline[0] = false;
            test_log("puck disconnect: pad %d back (cpu covered %.1fs)", P->pad, P->auto_time);
        }
        if (P->autop) s_disc_auto_seen = true;
    }
}

static void checks(void) {
    if (!test_active()) return;
    u32 tris = gfx_tris_last_frame(), draws = gfx_draws_last_frame();
    if (tris > s_tris_peak) s_tris_peak = tris;
    if (draws > s_draws_peak) s_draws_peak = draws;
    test_expect(s_time_total > s_prev_total, "match time went backwards");
    if (s_phase == PH_PLAY && s_prev_phase == PH_PLAY) test_expect(s_clock >= s_prev_clock, "play clock not monotonic");
    for (int i = 0; i < MAX_PUCKS; i++) {
        Puck* P = &g_ph.puck[i];
        if (!P->live) continue;
        test_expect(!bad_f(P->p.x) && !bad_f(P->p.z) && !bad_f(P->v.x) && !bad_f(P->v.z), "puck %d state is nan", i);
        test_expect(phys_inside(P->p, PUCK_R), "puck %d left the table at %.3f %.3f (v %.2f %.2f)", i, P->p.x, P->p.z, P->v.x, P->v.z);
        test_expect(v2_len(P->v) <= PUCK_MAX + 0.6f, "puck %d too fast (%.2f)", i, v2_len(P->v));
        test_digest_f32(P->p.x);
        test_digest_f32(P->p.z);
        test_digest_f32(P->v.x);
        test_digest_f32(P->v.z);
    }
    for (int i = 0; i < s_nmal; i++) {
        Mallet* m = &g_ph.mal[i];
        test_expect(!bad_f(m->p.x) && !bad_f(m->p.z), "mallet %d is nan", i);
        test_expect(zone_contains(&m->zone, m->p, 0.02f), "mallet %d left its zone at %.3f %.3f", i, m->p.x, m->p.z);
        for (int k = 0; k < MAX_PUCKS; k++) {
            Puck* P = &g_ph.puck[k];
            if (P->live)
                test_expect(v2_len(v2_sub(P->p, m->p)) > m->r + PUCK_R - 0.012f, "mallet %d overlaps puck %d: mallet %.3f %.3f puck %.3f %.3f phase %d", i, k,
                            m->p.x, m->p.z, P->p.x, P->p.z, s_phase);
        }
        for (int k = i + 1; k < s_nmal; k++)
            test_expect(v2_len(v2_sub(g_ph.mal[k].p, m->p)) > g_ph.mal[k].r + m->r - 0.01f, "mallets %d and %d overlap", i, k);
        test_digest_f32(m->p.x);
        test_digest_f32(m->p.z);
    }
    for (int s = 0; s < s_nside; s++) test_digest_u32((u32)s_score[s] | (u32)s << 8);
    test_digest_u32((u32)s_phase);
    test_digest_u32(s_rng.s);
    s_prev_total = s_time_total;
    s_prev_clock = s_clock;
    s_prev_phase = s_phase;

    if (s_phase == PH_INTRO && s_pt > 1.4f && s_pt <= 1.4f + DT) test_shot("intro");
    if (s_phase == PH_PLAY) {
        static const int at[] = {3, 12, 40, 103};
        static const char* nm[] = {"early", "rally", "mid", "frenzy"};
        for (int k = 0; k < 4; k++)
            if (s_play_frames == at[k] * 60) {
                test_shot(nm[k]);
                test_log("puck t=%ds tris=%u draws=%u score=%d %d %d %d", at[k], (unsigned)tris, (unsigned)draws, s_score[0], s_score[1], s_score[2],
                         s_score[3]);
            }
    }
    if (s_shot_first_goal > 0 && --s_shot_first_goal == 0) test_shot("first_goal");
    if (s_phase == PH_REPLAY && s_pt > 1.2f && s_pt <= 1.2f + DT) test_shot("replay");
    if (s_phase == PH_FINISH && s_pt > 0.8f && s_pt <= 0.8f + DT) test_shot("finish");
    if (s_phase == PH_TALLY && s_pt > 2.0f && s_pt <= 2.0f + DT) test_shot("tally");
}

// ---------------------------------------------------------------- update

// a ladder stage won moves on; anything else ends the match
static void after_match(void) {
    s_pt = 0;
    sfx_play(SFX_WHISTLE, 0.8f, 1.0f, 0);
    if (s_ladder && s_score[0] > s_score[1]) {
        s_beaten++;
        s_phase = PH_CLEAR;
        sfx_play(SFX_FANFARE, 0.8f, 1.0f, 0);
        scene_cheer(2.0f);
        test_log("puck ladder: stage %d cleared %d-%d", s_stage + 1, s_score[0], s_score[1]);
        return;
    }
    s_phase = PH_FINISH;
    music_finish();
    if (s_ladder) test_log("puck ladder: stage %d lost %d-%d", s_stage + 1, s_score[0], s_score[1]);
}

static void end_match(void) {
    s_time_up = true;
    after_match();
}

static bool update(void) {
    s_time_total += DT;
    s_pt += DT;
    s_ann_t += DT;
    s_rail_snd_t -= DT;
    s_upd_frame = gfx_frame_count();
    for (int i = 0; i < s_nmal; i++) control(i);
    scripts_update();
    // the ladder's sliding gate
    if (stage() && stage()->gate) {
        float z = 0.42f * sinf(s_time_total * 1.3f);
        for (int k = 0; k < 3; k++) g_ph.t.bump[g_ph.t.nbump - 3 + k].c = v2(0, z + (k - 1) * 0.09f);
    }

    bool replay = s_phase == PH_REPLAY;
    bool sim = s_phase == PH_INTRO || s_phase == PH_PLAY || s_phase == PH_SERVE || s_phase == PH_GOAL || s_phase == PH_FINISH;
    g_ph.held = s_phase == PH_INTRO;
    if (s_freeze > 0) {
        s_freeze--;
        sim = false;
    }
    if (sim) {
        phys_step();
        handle_events();
        count_goals();
    }
    if (replay) replay_apply();
    else {
        update_pucks_visual();
        if (s_phase == PH_PLAY || s_phase == PH_SERVE || s_phase == PH_GOAL) record();
    }
    // snapshot for the cpus' delayed view
    g_hist_head = (g_hist_head + 1) % HIST;
    Snap* sn = &g_hist[g_hist_head];
    sn->live = 0;
    for (int i = 0; i < MAX_PUCKS; i++) {
        sn->p[i] = g_ph.puck[i].p;
        sn->v[i] = g_ph.puck[i].v;
        if (g_ph.puck[i].live && !replay) sn->live |= (u8)(1 << i);
    }

    float limit = s_ladder ? LADDER_TIME : PLAY_TIME;
    switch (s_phase) {
        case PH_INTRO:
            if (s_pt >= (s_ladder && s_stage != s_stage0 ? 1.8f : INTRO_TIME)) {
                s_phase = PH_PLAY;
                s_pt = 0;
                // the hud countdown only voices its own 3-2-1, so later stages cue the start here
                if (s_ladder && s_stage != s_stage0) sfx_play(SFX_COUNT_GO, 0.9f, 1.0f, 0);
            }
            break;
        case PH_PLAY:
            s_clock += DT;
            s_play_frames++;
            shot_clock();
            if (!s_ladder && !s_frenzy && PLAY_TIME - s_clock <= FRENZY_AT && !s_overtime) {
                s_frenzy = true;
                drop_frenzy();
            }
            if (s_clock >= limit && !s_overtime) {
                s_clock = limit;
                if (leader_side() < 0 && (s_n > 1 || s_ladder)) {
                    s_overtime = true;
                    s_frenzy = false;
                    announce(s_nside > 2 ? "Overtime. First into the lead wins." : "Overtime. Next goal wins.");
                    sfx_play(SFX_WHISTLE, 0.8f, 1.0f, 0);
                    serve(s_serve_side);
                } else {
                    end_match();
                }
            } else if (s_overtime && s_clock >= limit + (s_ladder ? 30 : 45)) {
                end_match();
            }
            break;
        case PH_GOAL:
            if (s_won && s_pt >= WIN_HOLD) {
                start_replay();
            } else if (!s_won && s_pt >= GOAL_TIME) {
                s_phase = PH_SERVE;
                s_pt = 0;
                serve(s_serve_side);
            }
            break;
        case PH_SERVE:
            if (s_pt >= SERVE_TIME) {
                s_phase = PH_PLAY;
                s_pt = 0;
            }
            break;
        case PH_REPLAY:
            if (s_pt >= replay_time()) {
                memcpy(g_ph.puck, s_saved_puck, sizeof s_saved_puck);
                memcpy(g_ph.mal, s_saved_mal, sizeof s_saved_mal);
                sfx_play(SFX_CHEER, 0.7f, 1.0f, 0);
                after_match();
            }
            break;
        case PH_CLEAR:
            if (s_pt >= 2.2f) {
                if (s_stage + 1 < (int)N_STAGES) stage_begin(s_stage + 1);
                else {
                    s_phase = PH_FINISH;
                    s_pt = 0;
                }
            }
            break;
        case PH_FINISH:
            if (s_pt >= FINISH_TIME) {
                s_phase = PH_TALLY;
                s_pt = 0;
                sfx_play(SFX_FANFARE, 0.8f, 1.0f, 0);
                scene_cheer(3.0f);
            }
            break;
        case PH_TALLY:
            if (s_pt >= TALLY_TIME) {
                if (test_active()) log_summary();
                return true;
            }
            break;
        default: return true;
    }
    pebs_update();
    art_sparks_step();
    s_flash = approach(s_flash, 0, 6.0f);
    s_shake = approach(s_shake, 0, 10.0f);
    s_bump_v = v3_scale(v3_add(s_bump_v, v3_scale(s_bump, -260.0f * DT)), expf(-14.0f * DT));
    s_bump = v3_add(s_bump, v3_scale(s_bump_v, DT));
    checks();
    return false;
}

// ---------------------------------------------------------------- drawing

static void camera_for_frame(void) {
    V3 eye = s_vplay.eye, tgt = s_vplay.target;
    float fov = s_vplay.fovy;
    if (s_phase == PH_INTRO && (!s_ladder || s_stage == s_stage0)) {
        float u = ease_in_out(saturate(s_pt / 2.6f));
        eye = v3_lerp(v3(-3.6f, 1.2f, 4.4f), eye, u);
        tgt = v3_lerp(v3(-0.4f, 0.0f, 0.0f), tgt, u);
        fov = lerpf(40, fov, u);
    } else if (s_phase == PH_REPLAY) {
        // low behind the shot, looking into the mouth it went through
        const Goal* G = &g_ph.t.goal[s_goal_at];
        V2 in = v2_scale(G->out, -1), side = v2_perp(G->out);
        V2 e = v2_add(v2_add(G->c, v2_scale(in, 1.85f)), v2_scale(side, 0.7f)), t = v2_add(G->c, v2_scale(in, 0.45f));
        eye = v3(e.x, 0.62f, e.z);
        tgt = v3(t.x, 0.0f, t.z);
        fov = 34;
    } else if (s_phase == PH_TALLY || (s_phase == PH_FINISH && s_pt > 1.2f)) {
        float u = ease_in_out(saturate((s_phase == PH_TALLY ? s_pt + 1.2f : s_pt - 1.2f) / 1.4f));
        // a 4:3 picture is narrower: stand back until the players at both ends fit
        float a = maxf(1.0f, (16.0f / 9.0f) / (UI_W / 480.0f));
        eye = v3_lerp(eye, v3(0, 2.1f * a, 3.6f * g_cam_k * a), u);
        tgt = v3_lerp(tgt, v3(0, 0.0f, 0.0f), u);
        fov = lerpf(fov, 40, u);
    }
    float sway = gfx_sway(), sh = s_shake * 0.02f * sway;
    eye = v3_add(eye, v3_add(v3_scale(s_bump, 0.05f * sway), v3(sinf(s_time_total * 71) * sh, cosf(s_time_total * 63) * sh, 0)));
    view_make(&s_vdraw, eye, tgt, fov);
    Camera c = {tbl_w(eye), tbl_w(tgt), {0, 1, 0}, fov, 0.15f, 480.0f};
    gfx_camera(&c);
}

static void peb_mtx(int i, Mtx w) {
    Mtx l;
    mtx_trs(l, s_pl[i].at, s_pl[i].yaw, v3(PEB_SCALE, PEB_SCALE, PEB_SCALE));
    mtx_mul(w, g_tbl, l);
}

// real shadows for the players and the bodies on the table; must run before the first camera
static void draw_shadow_casters(void) {
    for (int i = 0; i < s_nmal; i++) {
        Mtx w;
        peb_mtx(i, w);
        s_peb_shadow[i] = gfx_shadow_begin(tbl_w(v3_add(s_pl[i].at, v3(0, 0.65f, 0))), 0.85f);
        if (s_peb_shadow[i] < 0) continue;
        peb_draw(peb_of(i), &s_pl[i].pose, w);
        gfx_shadow_end();
    }
    art_draw_bodies();
}

static void draw_pebs(void) {
    float deck = tbl_w(v3(0, -TABLE_H, 0)).y + 0.002f;
    for (int i = 0; i < s_nmal; i++) {
        Mtx w;
        peb_mtx(i, w);
        peb_draw(peb_of(i), &s_pl[i].pose, w);
        if (s_peb_shadow[i] >= 0) gfx_shadow_cast(s_peb_shadow[i], deck, 0.45f);
        else gfx_shadow_blob(tbl_w(v3(s_pl[i].at.x, -TABLE_H - 0.025f, s_pl[i].at.z)), 0.42f, 0.5f);
    }
    scene_draw(s_score, s_nside, s_side_col, (const char(*)[24])s_side_name);
}

// a fast puck draws a streak tinted by whoever struck it last; the replay takes its own from the recording
static void draw_streaks(void) {
    Trail t[MAX_PUCKS];
    for (int i = 0; i < MAX_PUCKS; i++) {
        const Puck* P = &g_ph.puck[i];
        t[i].n = 0;
        if (!P->live) continue;
        float speed = v2_len(P->v);
        if (s_phase == PH_REPLAY) {
            int f = (int)(s_pt * REPLAY_RATE);
            t[i].p[t[i].n++] = P->p;
            for (; t[i].n < TRAIL && f - t[i].n + 1 >= 0 && (rec_at(f - t[i].n + 1)->live >> i & 1); t[i].n++) t[i].p[t[i].n] = rec_at(f - t[i].n + 1)->pp[i];
            speed = t[i].n > 3 ? v2_len(v2_sub(t[i].p[1], t[i].p[3])) * 30.0f : 0;
        } else {
            for (; t[i].n < TRAIL; t[i].n++) t[i].p[t[i].n] = s_trail[i][(s_trail_head - 1 - t[i].n + TRAIL) % TRAIL];
        }
        t[i].alpha = 0.3f * saturate((speed - 1.6f) / 4.0f);
        t[i].col = P->last_touch >= 0 ? color_lerp(rgb(255, 226, 170), PLAYER_COLORS[P->last_touch], 0.55f) : rgb(255, 226, 170);
        if (t[i].alpha <= 0.01f) t[i].n = 0;
    }
    art_draw_streaks(t, MAX_PUCKS);
}

// clips a name to fit a plate
static void fit_text(char* out, int n, const char* s, float size, float w) {
    snprintf(out, n, "%s", s);
    for (int len = (int)strlen(out); len > 1 && text_width(out, size) > w; len--) {
        out[len - 1] = 0;
        if (len >= 3) out[len - 2] = '.';
    }
}

static void draw_scorebug(void) {
    // plates either side of the clock: colour bar on the outer edge, name, big score
    int nl = (s_nside + 1) / 2, nr = s_nside - nl;
    float gap = 8, h = 46, y = 14, inner = 80;
    for (int s = 0; s < s_nside; s++) {
        bool left = s < nl;
        int k = left ? s : s - nl, cnt = left ? nl : nr;
        float avail = UI_W * 0.5f - inner - UI_SAFE_X;
        float w = minf(cnt == 1 ? 200.0f : 160.0f, (avail - gap * (cnt - 1)) / cnt);
        float x = left ? UI_W * 0.5f - inner - (cnt - k) * w - (cnt - 1 - k) * gap : UI_W * 0.5f + inner + k * (w + gap);
        d2_skew_shadow(x, y + 3, w, h, 10, 0, 10, rgba(0, 12, 30, 60));
        d2_skew_rect_grad(x, y, w, h, 10, rgb(252, 252, 250), rgb(236, 239, 243));
        float bx = left ? x : x + w - 8;
        if (g_mode == MODE_TEAMS) {
            d2_skew_rect(bx + 5, y, 8, h * 0.5f, 5, PLAYER_COLORS[s]);
            d2_skew_rect(bx, y + h * 0.5f, 8, h * 0.5f, 5, PLAYER_COLORS[s + 2]);
        } else {
            d2_skew_rect(bx, y, 8, h, 10, s_side_col[s]);
        }
        text_font(FONT_UI);
        char nm[24];
        float tsize = w < 150 ? 14 : 16;
        fit_text(nm, sizeof nm, s_side_name[s], tsize, w - 62);
        text_draw(nm, left ? x + 18 : x + w - 18, y + h * 0.5f, tsize, left ? ALIGN_LEFT : ALIGN_RIGHT, rgb(50, 56, 72), NO_OUTLINE);
        text_font(FONT_DISPLAY);
        char sc[8];
        snprintf(sc, sizeof sc, "%d", s_score[s]);
        text_draw(sc, left ? x + w - 24 : x + 28, y + h * 0.5f + 1, 32, ALIGN_CENTER, C_INK, NO_OUTLINE);
        text_font(FONT_UI);
    }
}

// takes the clock's place once it has run out
static void draw_overtime(float t) {
    float in = ease_out_cubic(saturate(t / 0.3f)), pulse = 0.5f + 0.5f * sinf(t * 5);
    float w = 146, h = 48 * in, x = UI_W * 0.5f - w * 0.5f, y = 18 + (48 - h) * 0.5f;
    d2_skew_shadow(x, y + 4, w, h, 12, 0, 12, rgba(40, 0, 10, 70));
    d2_skew_rect(x, y, w, h, 12, color_lerp(rgb(206, 44, 52), rgb(236, 72, 66), pulse));
    text_font(FONT_DISPLAY);
    if (in > 0.7f) text_draw("OVERTIME", UI_W * 0.5f + 5, y + h * 0.5f + 1, 28, ALIGN_CENTER, WHITE, NO_OUTLINE);
    text_font(FONT_UI);
}

static void draw_announce(void) {
    if (s_ann_t > 2.6f || !s_ann[0]) return;
    float a = saturate(s_ann_t / 0.2f) * (1 - smoothstep(2.2f, 2.6f, s_ann_t));
    float size = 19, w = text_width(s_ann, size) + 56, h = 34;
    float x = UI_W * 0.5f - w * 0.5f, y = 72;
    d2_skew_shadow(x, y + 3, w, h, 8, 0, 10, rgba(0, 10, 30, (u8)(70 * a)));
    d2_skew_rect(x, y, w, h, 8, with_alpha(rgb(28, 36, 56), a));
    d2_skew_rect(x - 2, y, 7, h, 8, with_alpha(C_ACCENT, a));
    text_draw(s_ann, x + w * 0.5f + 3, y + h * 0.5f, size, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
}

static void draw_tags(void) {
    float a = saturate(s_pt * 2) * (1 - smoothstep(2.2f, 2.8f, s_pt));
    if (s_phase != PH_INTRO || a <= 0) return;
    labels_begin();
    for (int i = 0; i < s_nmal; i++) {
        float x, y;
        char tag[40];
        if (s_pl[i].human) snprintf(tag, sizeof tag, "P%d  %s", i + 1, peb_of(i)->name);
        else snprintf(tag, sizeof tag, "%s \xb7 %s", peb_of(i)->name, STYLE_NAME[s_pl[i].style]);
        if (view_project(&s_vdraw, v3_add(s_pl[i].at, v3(0, peb_height(peb_of(i)) * PEB_SCALE + 0.06f, 0)), &x, &y))
            labels_add(i, x, y, tag, PLAYER_COLORS_DARK[i], WHITE, 2, a);
    }
    labels_draw();
}

// the shot clock's last seconds as a closing ring round the puck
static void draw_shot_rings(void) {
    if (s_phase != PH_PLAY) return;
    for (int i = 0; i < MAX_PUCKS; i++) {
        float x, y;
        V2 p = g_ph.puck[i].p;
        if (!g_ph.puck[i].live || s_hold_side[i] < 0 || s_hold_t[i] < SHOT_CLOCK - 3) continue;
        if (!view_project(&s_vdraw, v3(p.x, PUCK_H, p.z), &x, &y)) continue;
        float left = saturate((SHOT_CLOCK - s_hold_t[i]) / 3.0f);
        d2_ring(x, y, 22, 3, 0, TAU_F, rgba(16, 20, 32, 110));
        d2_ring(x, y, 22, 3, 0, TAU_F * left, rgb(255, 184, 64));
    }
}

static void draw_tally(void) {
    int place[MAX_MALLETS];
    for (int s = 0; s < s_nside; s++) {
        place[s] = 1;
        for (int t = 0; t < s_nside; t++)
            if (s_score[t] > s_score[s]) place[s]++;
    }
    static const char* ORD[] = {"", "1ST", "2ND", "3RD", "4TH"};
    float gap = 12, w = minf(200, (UI_W - 2 * UI_SAFE_X - (s_nside - 1) * gap) / s_nside), h = 104;
    float row = s_nside * w + (s_nside - 1) * gap;
    for (int s = 0; s < s_nside; s++) {
        float a = saturate((s_pt - 0.3f - s * 0.1f) / 0.3f);
        if (a <= 0) continue;
        // three stand left, right and behind the table: each card belongs under its own player, clear of the bodies
        int col = s_nside == 3 && s ? 3 - s : s;
        float x = UI_W * 0.5f - row * 0.5f + col * (w + gap), y = (s_nside == 3 ? 326 : UI_H * 0.5f - 30) + (1 - a) * 12;
        d2_shadow(x, y + 4, w, h, 6, 14, rgba(0, 12, 30, (u8)(90 * a)));
        d2_rrect(x, y, w, h, 6, with_alpha(rgb(250, 250, 248), a));
        d2_skew_rect(x, y, w * 0.45f, 26, 7, with_alpha(place[s] == 1 ? s_side_col[s] : rgb(96, 102, 118), a));
        text_font(FONT_DISPLAY);
        text_draw(ORD[clampi(place[s], 1, 4)], x + 12, y + 13, 18, ALIGN_LEFT, with_alpha(WHITE, a), NO_OUTLINE);
        char sc[12];
        snprintf(sc, sizeof sc, "%d", s_score[s]);
        text_draw(sc, x + w * 0.5f, y + 58, 40, ALIGN_CENTER, with_alpha(C_INK, a), NO_OUTLINE);
        text_font(FONT_UI);
        char nm[24];
        fit_text(nm, sizeof nm, s_side_name[s], 14, w - 20);
        text_draw(nm, x + w * 0.5f, y + 88, 14, ALIGN_CENTER, with_alpha(rgb(90, 96, 114), a), NO_OUTLINE);
        d2_rect(x + 12, y + h - 3, w - 24, 3, with_alpha(s_side_col[s], a));
    }
}

static void panel(float x, float y, float w, float h, float a) {
    d2_shadow(x, y + 4, w, h, 6, 12, rgba(0, 12, 30, (u8)(80 * a)));
    d2_rrect(x, y, w, h, 6, with_alpha(rgb(250, 250, 248), a));
}

static void draw_stage_hud(void) {
    if (!s_ladder || s_phase == PH_TALLY || s_phase == PH_REPLAY) return;
    const Stage* st = stage();
    if (s_phase == PH_INTRO) {
        float len = s_stage == s_stage0 ? INTRO_TIME : 1.8f;
        float a = saturate(s_pt / 0.25f) * (1 - smoothstep(len - 0.3f, len, s_pt));
        // sits between the countdown above and the controls hint below
        float w = 400, h = 84, x = UI_W * 0.5f - w * 0.5f, y = 267;
        panel(x, y, w, h, a);
        d2_skew_rect(x, y, 150, 30, 8, with_alpha(rgb(30, 46, 78), a));
        text_font(FONT_DISPLAY);
        char buf[24];
        snprintf(buf, sizeof buf, "STAGE %d", s_stage + 1);
        text_draw(buf, x + 76, y + 15, 20, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
        text_draw(st->name, x + w * 0.5f, y + 44, 25, ALIGN_CENTER, with_alpha(C_INK, a), NO_OUTLINE);
        text_font(FONT_UI);
        char line[96];
        snprintf(line, sizeof line, "vs %s, %s.  %s", peb_of(1)->name, STYLE_NAME[st->style], st->twist);
        text_draw(line, x + w * 0.5f, y + 69, 15 * minf(1, (w - 32) / text_width(line, 15)), ALIGN_CENTER, with_alpha(rgb(80, 88, 108), a), NO_OUTLINE);
        return;
    }
    // where you are on the ladder: in the free corner beside the score, under it on a 4:3 picture
    float w = 112, h = 46, x = UI_SAFE_X, y = UI_W > 800 ? 14 : 66;
    d2_skew_shadow(x, y + 3, w, h, 10, 0, 10, rgba(0, 12, 30, 60));
    d2_skew_rect_grad(x, y, w, h, 10, rgb(252, 252, 250), rgb(236, 239, 243));
    text_font(FONT_DISPLAY);
    char buf[24];
    snprintf(buf, sizeof buf, "STAGE %d / %d", s_stage + 1, (int)N_STAGES);
    text_draw(buf, x + 16, y + 16, 18, ALIGN_LEFT, C_INK, NO_OUTLINE);
    text_font(FONT_UI);
    float ns = 12 * minf(1, (w - 28) / text_width(st->name, 12));
    text_draw(st->name, x + 13, y + 34, ns, ALIGN_LEFT, rgb(80, 88, 108), NO_OUTLINE);
}

static void draw_ladder_tally(void) {
    float a = saturate((s_pt - 0.3f) / 0.3f);
    if (a <= 0) return;
    float w = 340, h = 120, x = UI_W * 0.5f - w * 0.5f, y = UI_H * 0.5f - 40 + (1 - a) * 12;
    panel(x, y, w, h, a);
    d2_skew_rect(x, y, 150, 28, 8, with_alpha(rgb(30, 46, 78), a));
    text_font(FONT_DISPLAY);
    text_draw("THE LADDER", x + 76, y + 14, 18, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
    char buf[32];
    snprintf(buf, sizeof buf, "%d / %d", s_beaten, (int)N_STAGES);
    text_draw(buf, x + w * 0.5f, y + 64, 44, ALIGN_CENTER, with_alpha(C_INK, a), NO_OUTLINE);
    text_font(FONT_UI);
    text_draw("opponents beaten", x + w * 0.5f, y + 100, 15, ALIGN_CENTER, with_alpha(rgb(90, 96, 114), a), NO_OUTLINE);
}

static void draw_hud(void) {
    d2_begin();
    if (s_phase == PH_REPLAY) {
        // letterbox and a replay plate: the cut reads as a broadcast replay
        float len = replay_time(), k = ease_out_cubic(saturate(s_pt / 0.25f)) * (1 - smoothstep(len - 0.25f, len, s_pt));
        d2_rect(0, 0, UI_W, 46 * k, rgb(8, 10, 16));
        d2_rect(0, UI_H - 46 * k, UI_W, 46 * k, rgb(8, 10, 16));
        float x = UI_SAFE_X + 8, y = 60;
        d2_skew_rect(x, y, 128, 30, 8, with_alpha(C_ACCENT, k));
        text_font(FONT_DISPLAY);
        text_draw("REPLAY", x + 66, y + 15, 20, ALIGN_CENTER, with_alpha(WHITE, k), NO_OUTLINE);
        text_font(FONT_UI);
        return;
    }
    draw_tags();
    draw_shot_rings();
    float limit = s_ladder ? LADDER_TIME : PLAY_TIME;
    // the introductions have the top of the picture to themselves
    if (s_phase != PH_INTRO || s_pt > 2.6f || (s_ladder && s_stage != s_stage0)) {
        draw_scorebug();
        if (s_overtime && s_phase != PH_TALLY) draw_overtime(s_clock - limit);
        else if (s_phase != PH_TALLY) hud_timer(limit - s_clock);
    }
    draw_announce();
    if (s_phase == PH_INTRO && (!s_ladder || s_stage == s_stage0)) hud_countdown(s_pt);
    else if (s_phase == PH_PLAY && s_pt < 1.2f && s_clock < s_pt + 0.1f) hud_countdown(INTRO_TIME + s_pt);
    // the drop is seen before the banner sweeps in, and the banner is gone before the serve
    float bt = s_pt - 0.35f;
    if (s_phase == PH_GOAL && !s_won)
        hud_banner(s_last_scorer >= 0 ? s_own_goal ? "OWN GOAL" : "GOAL" : "NO POINT", bt < 1.0f ? bt : bt + 0.75f,
                   s_last_scorer >= 0 ? s_side_col[s_last_scorer] : rgb(110, 116, 132));
    const char* fin = s_ladder ? (s_beaten >= (int)N_STAGES ? "LADDER CLEAR" : "LADDER OVER") : s_time_up ? "TIME UP" : "FINISH";
    if (s_phase == PH_FINISH) hud_banner(fin, s_pt, rgb(214, 104, 46));
    if (s_phase == PH_CLEAR) hud_banner("STAGE CLEAR", s_pt, rgb(36, 116, 118));
    if (s_phase == PH_TALLY) {
        if (s_ladder) draw_ladder_tally();
        else draw_tally();
    }
    draw_stage_hud();
    if (s_phase == PH_INTRO && s_pt > 0.4f && (!s_ladder || s_stage == s_stage0)) {
        float a = saturate((s_pt - 0.4f) / 0.3f) * (1 - smoothstep(2.6f, 3.0f, s_pt));
        hud_hint("[PTR] Move your mallet   [A] Plant for power   [B] Lunge", a);
    }
    if (s_flash > 0.01f) d2_rect(0, 0, UI_W, UI_H, rgba(255, 248, 230, (u8)(s_flash * 70)));
}

static void draw(void) {
    if (test_active()) pause_script_draw();
    draw_shadow_casters();
    camera_for_frame();
    world_draw_sky();
    // the table first: the island behind it is then dropped before it is textured
    art_draw_table_body();
    world_draw_island();
    art_draw_table();
    draw_pebs();
    art_draw_bodies_shadow();
    world_draw_sea(0);
    draw_streaks();
    fx_draw();
    draw_hud();
}

// ---------------------------------------------------------------- results / icon

static void results(MatchResult* r) {
    snprintf(r->stat_name, sizeof r->stat_name, s_ladder ? "Stages" : "Goals");
    r->record_score = -1;
    if (s_ladder) {
        r->score[0] = s_beaten;
        snprintf(r->label[0], sizeof r->label[0], "%d of %d", s_beaten, (int)N_STAGES);
        if (s_set.human[0] && s_pl[0].auto_time < 3.0f) r->record_score = s_beaten;
        return;
    }
    for (int i = 0; i < s_n; i++) {
        int s = s_pl[i].side;
        if (g_mode == MODE_FFA) {
            r->score[i] = s_score[s];
            snprintf(r->label[i], sizeof r->label[i], "%d goal%s", s_score[s], s_score[s] == 1 ? "" : "s");
        } else {
            r->score[i] = s_score[s] * 100 - s_score[1 - s];
            snprintf(r->label[i], sizeof r->label[i], "%d - %d", s_score[s], s_score[1 - s]);
        }
    }
}

static void format_score(int score, char* out, int out_size) { snprintf(out, out_size, "%d of %d", score, (int)N_STAGES); }

static void shutdown(void) {
    test_exempt_frame();
    art_free();
    scene_free();
    world_set_time(s_prev_time);
    world_life_focus(v3(0, 0, 0), 0);
    audio_ambience_volume(1.0f);
    audio_ambience(AMB_NONE, false);
    g_cam_k = 1;
    for (int i = 0; i < s_nmal; i++)
        if (s_pl[i].bot) sim_hold(s_pl[i].pad, 0);
}

// emblem: a puck and mallet on lacquered mahogany inside a brass ring
static void icon(float cx, float cy, float size, float t) {
    float s = size / 100.0f;
    d2_circle(cx, cy, 48 * s, C_BRASS2);
    d2_circle_grad(cx, cy, 45 * s, rgb(150, 74, 46), rgb(104, 46, 30));
    for (int k = -1; k <= 1; k++) d2_line(cx - 40 * s, cy + k * 22 * s, cx + 40 * s, cy + k * 22 * s, 1.0f * s, rgba(40, 18, 12, 110));
    d2_line(cx, cy - 44 * s, cx, cy + 44 * s, 2 * s, C_BRASS2);
    float px = cx - 12 * s + sinf(t * 2) * 3 * s, py = cy + 10 * s;
    d2_circle(px + 2 * s, py + 3 * s, 13 * s, rgba(20, 10, 6, 90));
    d2_circle(px, py, 13 * s, rgb(32, 28, 28));
    d2_circle(px, py, 10.5f * s, rgb(236, 226, 204));
    d2_ring(px, py, 6.5f * s, 1.6f * s, 0, TAU_F, C_BRASS2);
    float mx = cx + 16 * s, my = cy - 12 * s;
    d2_circle(mx + 3 * s, my + 4 * s, 17 * s, rgba(20, 10, 6, 90));
    d2_circle(mx, my, 17 * s, rgb(196, 72, 60));
    d2_circle_grad(mx - 2 * s, my - 2 * s, 11 * s, rgb(236, 120, 104), rgb(196, 72, 60));
    d2_ring(mx, my, 6 * s, 1.8f * s, 0, TAU_F, C_BRASS2);
    d2_circle(mx, my, 4 * s, rgb(214, 90, 76));
}

static const GameVariant VARIANTS[] = {
    {"Two Teams", "Two against two on the long table.", 4, 4},
    {"Free-for-All", "Everyone guards a goal on the square table.", 4, 4},
    {NULL, NULL, 0, 0},
};

const GameDef game_puck = {
    "puck",
    "Pier Puck",
    "A lacquered table at the end of the pier. Bank it, bury it.",
    {"[PTR] Move your mallet", "[A] Hold to plant for a heavy strike", "[B] Lunge"},
    {176, 112, 64, 255},
    MUS_PUCK,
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
    .goal = "First to seven goals wins, or the most after two minutes.",
    .goal_solo = "Twelve opponents in a row. First to three goals moves on.",
};
