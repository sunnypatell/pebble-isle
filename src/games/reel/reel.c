// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// reel deal: early morning off the end of the pier. cast with the pointer (hold A to load the
// rod, release or flick for distance), read the water, strike when the float goes under, then
// play the fish against the line. biggest haul by weight wins; solo, fill twelve requests
#include "reel.h"
#include "../../core/audio.h"
#include "../../core/crowd.h"
#include "../../core/world_life.h"
#include "../../core/draw2d.h"
#include "../../core/fx.h"
#include "../../core/hud.h"
#include "../../core/input.h"
#include "../../core/labels.h"
#include "../../core/mem.h"
#include "../../core/save.h"
#include "../../core/test.h"
#include "../../core/world.h"

#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <stdlib.h>

#define PLAY_TIME    90.0f
#define FRENZY_AT    15.0f
#define INTRO_TIME   3.0f
#define INTRO_FRONT  1.7f           // the opening look at the anglers before the countdown
#define FINISH_TIME  2.6f
#define OVERTIME     6.0f           // how long a fish hooked before the horn may still be played
#define TALLY_TIME   4.2f

// ---------------------------------------------------------------- solo requests

const Request REQUESTS[N_REQUESTS] = {
    {"First Light", "Land any two fish.", 60, RQ_ANY, -1, 2, 0, 0, 0, -1},
    {"Snapper Trio", "Three Pier Snapper. They live under the pier.", 75, RQ_SPECIES, SP_SNAPPER, 3, 0, 0, 0, HAB_PILINGS},
    {"Over the Sandbar", "Two fish from over the sandbar.", 90, RQ_HABITAT, -1, 2, 0, 0, 0, HAB_SANDBAR},
    {"Weed Line", "A Kelp Wrasse from the weed bed.", 75, RQ_SPECIES, SP_WRASSE, 1, 0, 0, 0, HAB_WEED},
    {"Moving Bait", "Three Barred Mackerel. They chase a bait that moves.", 60, RQ_SPECIES, SP_MACKEREL, 3, 0, 0, 0, HAB_OPEN},
    {"Nothing Under 40", "Three in a row of 40 cm or more.", 100, RQ_MINLEN, -1, 3, 40, 0, 0, HAB_CHANNEL},
    {"Crowded Pier", "Land three before either regular does.", 90, RQ_RACE, -1, 3, 0, 2, ST_BRUTE, -1},
    {"Four Kinds", "Four different species.", 100, RQ_KINDS, -1, 4, 0, 0, 0, -1},
    {"Heavy Hitter", "One fish of 4 kg or more.", 75, RQ_WEIGHT, -1, 1, 4000, 0, 0, HAB_CHANNEL},
    {"Clean Lines", "Four in a row without losing one or hooking junk.", 85, RQ_CLEAN, -1, 4, 0, 0, 0, -1},
    {"Ghost on the Flats", "A Ghost Bonefish from the sandbar. None stays long.", 75, RQ_SPECIES, SP_BONEFISH, 1, 0, 0, 0, HAB_SANDBAR},
    {"The Old One", "It lives under the pier and only trusts a bait left still.", 120, RQ_OLDONE, SP_OLDONE, 1, 0, 0, 0, HAB_PILINGS},
};

// ---------------------------------------------------------------- state

int g_phase;
float g_pt;
MatchSetup g_set;
bool g_ladder;
int g_stage;
int g_variant;
float g_time, g_clock;
bool g_frenzy;
Rng g_rr;
Ring g_ring[MAX_RINGS];
int g_req_progress, g_req_fail;
FishLog g_log;

extern const GameDef game_reel;

static Peb s_cpu_peb[MAX_ANGLERS];
static TimeOfDay s_prev_time;
static int s_ring_next;
static int s_stage0, s_filled, s_tries;
static bool s_opening;               // the full opening: the first stage, and whenever the line-up changes
static float s_over_t;
static bool s_log_dirty;
static float s_shake;
static int s_freeze;
static char s_ann[56];
static GXColor s_ann_col;
static float s_ann_t;
static int s_req_kinds_mask, s_req_rival_max;
static u32 s_upd_frame;
static int s_play_frames;
static bool s_last10;
static int s_drag_loop[MAX_ANGLERS], s_reel_loop[MAX_ANGLERS];

// metrics
static int s_lead_changes, s_leader = -1;
static int s_catch_total, s_junk_total, s_lost_total, s_rare_total;
static float s_prev_total, s_prev_clock;
static int s_prev_phase;
static int s_pause_at, s_pause_n, s_disc_at, s_disc_len;
static bool s_disc_auto_seen;
static float s_clock_at_pause;
static u32 s_tris_peak, s_draws_peak;
static int s_shot_catch, s_shot_fight;
static int s_peb_shadow[MAX_ANGLERS];
static int s_gallery;

// where the frame goes (autotest only): logged every few seconds
enum { PF_UPDATE, PF_CASTERS, PF_WORLD, PF_UNDER, PF_SURFACE, PF_FISH, PF_OVER, PF_PEBS, PF_GEAR, PF_FX, PF_HUD, PF_COUNT };
static const char* PF_NAME[PF_COUNT] = {"update", "casters", "world", "under", "surface", "fish", "over", "pebs", "gear", "fx", "hud"};
static u64 s_pf[PF_COUNT], s_pf_t;
static u32 s_pf_n;
static void pf_begin(void) { s_pf_t = gettime(); }
static void pf_mark(int k) {
    u64 t = gettime();
    s_pf[k] += t - s_pf_t;
    s_pf_t = t;
}
static void pf_report(void) {
    if (!test_active() || !s_pf_n) return;
    char line[256];
    int n = 0;
    for (int k = 0; k < PF_COUNT; k++) n += snprintf(line + n, sizeof line - n, " %s=%.2f", PF_NAME[k], ticks_to_microsecs(s_pf[k]) / 1000.0f / s_pf_n);
    test_log("reel profile ms/frame:%s", line);
    memset(s_pf, 0, sizeof s_pf);
    s_pf_n = 0;
}

// view in world space, so pointer picking never depends on the last frame's draw
typedef struct { V3 eye, target, fwd, right, up; float fovy, f, aspect; } View;
static View s_vplay;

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

bool view_project_world(V3 p, float* ux, float* uy) {
    const View* v = &s_vplay;
    V3 d = v3_sub(p, v->eye);
    float z = v3_dot(d, v->fwd);
    if (z < 0.05f) return false;
    *ux = (0.5f + 0.5f * v->f / v->aspect * v3_dot(d, v->right) / z) * UI_W;
    *uy = (0.5f - 0.5f * v->f * v3_dot(d, v->up) / z) * UI_H;
    return true;
}

bool pick_water(float ux, float uy, V3* hit) {
    const View* v = &s_vplay;
    float nx = ux / UI_W * 2 - 1, ny = 1 - uy / UI_H * 2;
    V3 d = v3_norm(v3_add(v->fwd, v3_add(v3_scale(v->right, nx * v->aspect / v->f), v3_scale(v->up, ny / v->f))));
    if (d.y > -0.02f) d.y = -0.02f;
    float t = -v->eye.y / d.y;
    *hit = v3(v->eye.x + d.x * t, 0, v->eye.z + d.z * t);
    return !bad_f(hit->x) && !bad_f(hit->z);
}

float pan_of(float x) { return clampf((PIER_CX - x) / 14.0f, -1, 1) * 0.7f; }

void announce(const char* s, GXColor c) {
    snprintf(s_ann, sizeof s_ann, "%s", s);
    s_ann_col = c;
    s_ann_t = 0;
}

void kick(float amount, int freeze) {
    s_shake = maxf(s_shake, amount);
    if (freeze > s_freeze) s_freeze = freeze;
}

void rumble(int slot, int frames) {
    if (slot >= 0 && slot < g_nang && g_ang[slot].human && !g_ang[slot].bot) input_rumble(g_ang[slot].pad, frames);
}

const Peb* peb_of(int i) { return i < g_set.count ? &g_set.peb[i] : &s_cpu_peb[i]; }

void ring_add(V3 p, float size, float life, float alpha, int kind) {
    Ring* r = &g_ring[s_ring_next];
    s_ring_next = (s_ring_next + 1) % MAX_RINGS;
    r->p = v3(p.x, 0, p.z);
    r->size = size;
    r->life = life;
    r->age = 0;
    r->alpha = alpha;
    r->kind = (u8)kind;
}

float match_limit(void) { return g_ladder ? REQUESTS[g_stage].time : PLAY_TIME; }
float time_left(void) { return maxf(0, match_limit() - g_clock); }

void log_count(const char* what, int i) {
    if (!test_active()) return;
    test_log("reel t=%.1f slot %d %s", g_clock, i, what);
}

// ---------------------------------------------------------------- fish log (save blob)

static void log_load(void) {
    memset(&g_log, 0, sizeof g_log);
    const u8* b = save_game_blob("reel");
    FishLog l;
    memcpy(&l, b, sizeof l);
    if (l.magic == 'R' && l.version == 1) g_log = l;
    else {
        g_log.magic = 'R';
        g_log.version = 1;
    }
    s_log_dirty = false;
}

static void log_store(void) {
    if (!s_log_dirty) return;
    memcpy(save_game_blob("reel"), &g_log, sizeof g_log);
    if (!test_active()) save_commit();
    s_log_dirty = false;
}

int log_species_count(void) {
    int n = 0;
    for (int i = 0; i < N_REAL; i++) n += g_log.count[i] > 0;
    return n;
}

// ---------------------------------------------------------------- catches

static int standing(int i) { return g_variant == VAR_TROPHY ? g_ang[i].best_pts : g_ang[i].score; }

// 1-based, ties share a place, as on the results screen
int reel_place(int i) {
    int p = 1;
    for (int j = 0; j < g_nang; j++) p += standing(j) > standing(i);
    return p;
}

static int leader(void) {
    int best = -1, bs = -1;
    bool tie = false;
    for (int i = 0; i < g_nang; i++) {
        int s = standing(i);
        if (s > bs) {
            bs = s;
            best = i;
            tie = false;
        } else if (s == bs) tie = true;
    }
    return tie || bs <= 0 ? -1 : best;
}

static void request_progress(int i, const Fish* f) {
    if (!g_ladder || g_phase != PH_PLAY) return;
    const Request* R = &REQUESTS[g_stage];
    bool junk = sp_junk(f->sp);
    if (i != 0) {
        if (R->kind == RQ_RACE && !junk) {
            int n = g_ang[i].catches;
            if (n > s_req_rival_max) s_req_rival_max = n;
            if (n >= R->count) g_req_fail = 1;
        }
        return;
    }
    int hab = f->hook_hab;
    switch (R->kind) {
        case RQ_ANY: if (!junk) g_req_progress++; break;
        case RQ_SPECIES:
        case RQ_OLDONE: if (f->sp == R->sp) g_req_progress++; break;
        case RQ_HABITAT: if (!junk && hab == R->hab) g_req_progress++; break;
        case RQ_MINLEN:
            // judged on the size the card shows
            if (!junk && (int)(f->len + 0.5f) >= R->min_len) g_req_progress++;
            else if (!junk) {
                if (g_req_progress > 0) announce("Under 40 cm. Back to zero.", rgb(214, 104, 46));
                g_req_progress = 0;
            }
            break;
        case RQ_RACE: if (!junk) g_req_progress++; break;
        case RQ_KINDS:
            if (!junk && !(s_req_kinds_mask & (1 << f->sp))) {
                s_req_kinds_mask |= 1 << f->sp;
                g_req_progress++;
            }
            break;
        case RQ_WEIGHT: if (!junk && f->grams + 5 >= R->min_len) g_req_progress++; break;
        case RQ_CLEAN:
            if (junk) {
                if (g_req_progress > 0) announce("Junk on the line. Back to zero.", rgb(214, 104, 46));
                g_req_progress = 0;
            } else g_req_progress++;
            break;
    }
}

void on_catch(int i, int fi) {
    Angler* A = &g_ang[i];
    Fish* f = &g_fish[fi];
    const Species* s = &SPECIES[f->sp];
    bool junk = sp_junk(f->sp);
    int pts = g_phase == PH_PLAY || g_phase == PH_FINISH ? fish_points(f->sp, f->grams) : 0;
    A->card_sp = f->sp;
    A->card_len = f->len;
    A->card_g = f->grams;
    A->card_pts = pts;
    A->card_t = 0;
    A->card_pb = A->card_new = false;
    int before = g_req_progress;
    if (junk) {
        A->junk++;
        s_junk_total++;
        sfx_play(SFX_AWW, 0.25f, 1.1f, pan_of(A->at.x));
    } else {
        A->catches++;
        s_catch_total++;
        A->score += pts;
        A->kg += f->grams * 0.001f;
        if (pts > A->best_pts) {
            A->best_pts = pts;
            A->best_sp = f->sp;
            A->best_len10 = (int)(f->len * 10);
        }
        if (s->rarity >= RAR_RARE) s_rare_total++;
        // the fish log keeps the console's best of each species
        if (A->human && !A->autop) {
            int cm = clampi((int)(f->len + 0.5f), 1, 255);
            if (g_log.count[f->sp] == 0) A->card_new = true;
            else if (cm > g_log.best_cm[f->sp]) A->card_pb = true;
            if (cm > g_log.best_cm[f->sp]) g_log.best_cm[f->sp] = (u8)cm;
            if (g_log.count[f->sp] < 255) g_log.count[f->sp]++;
            if (g_log.total < 65535) g_log.total++;
            s_log_dirty = true;
        }
        bool big = pts >= BIG_CATCH || s->rarity >= RAR_RARE;
        sfx_play(big ? SFX_FANFARE : SFX_COIN, (big ? 0.55f : 0.5f) * (A->human ? 1.0f : 0.6f), 1.0f, pan_of(A->at.x));
        if (A->card_new || A->card_pb) sfx_play(SFX_SPARKLE, 0.6f, 1.0f, pan_of(A->at.x));
        if (big) {
            world_life_react(LIFE_APPLAUSE);
            if (A->human) kick(0.4f, 4);
            fx_burst(FX_STAR, v3(A->at.x, DECK_Y + 2.0f, A->at.z), 10, 1.4f, rgba(255, 230, 150, 255), 0.09f);
        }
        if (f->len < 22 && rng_f(&g_rr) < 0.6f) art_scrap(i);
    }
    rumble(i, junk ? 3 : 8);
    log_count(junk ? "junk" : "catch", i);
    if (test_active())
        test_log("reel catch slot %d: %s %.1f cm %.0f g %d pts (fight %.1fs)", i, s->name, f->len, f->grams, pts, A->fight_t);
    request_progress(i, f);
    A->card_step = g_req_progress > before ? g_req_progress : i > 0 && !junk && g_ladder ? A->catches : 0;
    int ld = leader();
    if (ld >= 0 && ld != s_leader) {
        if (s_leader >= 0) s_lead_changes++;
        s_leader = ld;
    }
    if (s_shot_catch == 0 && !junk) s_shot_catch = 40;
}

void on_lost(int i, int why) {
    Angler* A = &g_ang[i];
    if (why != LOST_LATE) s_lost_total++;
    if (why == LOST_SNAP) {
        sfx_play(SFX_LINE_SNAP, 0.7f, 1.0f, pan_of(A->at.x));
        if (A->human) kick(0.25f, 0);
        rumble(i, 6);
    } else if (why == LOST_THROWN) {
        sfx_play(SFX_SPLASH_SMALL, 0.5f, 0.8f, pan_of(A->at.x));
        rumble(i, 3);
    } else {
        sfx_play(SFX_SPLASH_SMALL, why == LOST_LATE ? 0.25f : 0.45f, 1.3f, pan_of(A->lure.x));
    }
    A->card_sp = -2 - why;
    A->card_t = 0;
    if (g_ladder && i == 0 && REQUESTS[g_stage].kind == RQ_CLEAN && why <= LOST_THROWN && g_phase == PH_PLAY) {
        if (g_req_progress > 0) announce("Lost one. Back to zero.", rgb(214, 104, 46));
        g_req_progress = 0;
    }
}

// ---------------------------------------------------------------- setup

static bool is_guest(const Peb* p) {
    for (int k = 0; k < peb_guest_count(); k++)
        if (!memcmp(peb_guest(k), p, sizeof *p)) return true;
    return false;
}

static bool is_taken(const char* name, int n) {
    for (int i = 0; i < n; i++)
        if (!strncmp(i ? s_cpu_peb[i].name : g_set.peb[0].name, name, sizeof g_set.peb[0].name)) return true;
    return false;
}

static int maxi_guest(void) { return peb_guest_count() > 0 ? peb_guest_count() : 1; }
// the long opening (front shot and countdown) covers a new line-up; other requests and retries get a short one
bool reel_first_intro(void) { return !g_ladder || s_opening; }
static void camera_setup(void);

static void onlookers_setup(void) {
    Peb p[MAX_ANGLERS];
    for (int i = 0; i < g_nang; i++) p[i] = *peb_of(i);
    world_life_players(p, g_nang);
}

static void stage_begin(int n, bool first) {
    g_stage = n;
    const Request* R = &REQUESTS[n];
    s_opening = first || g_nang != 1 + R->rivals;
    g_nang = 1 + R->rivals;
    for (int i = 1, ng = peb_guest_count(); i < g_nang && ng > 0; i++) {
        int k = (int)((g_set.seed + i * 5 + n * 3) % (u32)ng);
        for (int tries = 0; tries < ng && is_taken(peb_guest(k)->name, i); tries++) k = (k + 1) % ng;
        s_cpu_peb[i] = *peb_guest(k);
    }
    MatchSetup s = g_set;
    s.count = 1;
    Angler was = g_ang[0];
    anglers_init(&s, R->rivals ? R->rival_style : -1);
    if (!first) angler_carry_on(0, &was);
    // the regulars are friendly, unhurried anglers
    for (int i = 1; i < g_nang; i++) g_ang[i].skill = 0;
    g_req_progress = 0;
    g_req_fail = 0;
    s_req_kinds_mask = 0;
    s_req_rival_max = 0;
    g_clock = s_over_t = 0;
    s_last10 = false;
    fish_spawn_round(first);
    camera_setup();
    if (!first) onlookers_setup();
    g_phase = PH_INTRO;
    g_pt = 0;
    test_log("reel ladder: request %d %s (%s), %d rivals", n + 1, R->name, R->text, R->rivals);
}

static void camera_setup(void) {
    // the shared view: behind the anglers, over the rail and out across the water
    float k = maxf(1.0f, (16.0f / 9.0f) / (UI_W / 480.0f));
    float narrow = g_nang == 2 ? 0.92f : 1.0f;
    V3 eye = v3(PIER_CX, 5.9f, 38.8f);
    V3 tgt = v3(PIER_CX, 0.4f, 57.0f);
    V3 back = v3_sub(eye, tgt);
    // on 4:3 a wider lens does most of the work, so the anglers keep their size
    eye = v3_add(tgt, v3_scale(back, (1.0f + (k - 1.0f) * 0.3f) * narrow));
    view_make(&s_vplay, eye, tgt, 50.0f + (k - 1.0f) * 14.0f);
}

// where the opening shot cuts to: over their shoulders, before it settles onto the water
static Camera cut_view(void) {
    return (Camera){v3_add(s_vplay.eye, v3(0, 0.8f, -1.2f)), s_vplay.target, {0, 1, 0}, s_vplay.fovy, 0.2f, 900.0f};
}

static void init(const MatchSetup* setup) {
    test_exempt_frame();
    g_set = *setup;
    g_set.count = clampi(setup->count, 1, MAX_PLAYERS);
    g_rr.s = setup->seed * 747796405u + 2891336453u;
    g_phase = PH_INTRO;
    g_pt = g_time = g_clock = s_over_t = 0;
    g_frenzy = false;
    // ways to play: the requests ladder alone, a haul for everyone, or one trophy fish each
    int v = setup->variant;
    if (!game_variant_fits(&game_reel, v, g_set.count)) v = game_variant_next(&game_reel, v, 1, g_set.count);
    g_variant = v < 0 ? VAR_HAUL : v;
    memset(g_ring, 0, sizeof g_ring);
    for (int k = 0; k < MAX_RINGS; k++) g_ring[k].life = 0, g_ring[k].age = 1;
    s_ring_next = 0;
    s_freeze = 0;
    s_shake = 0;
    s_ann[0] = 0;
    s_ann_t = 99;
    s_play_frames = 0;
    s_last10 = false;
    s_lead_changes = 0;
    s_leader = -1;
    s_catch_total = s_junk_total = s_lost_total = s_rare_total = 0;
    s_prev_total = -1;
    s_prev_clock = 0;
    s_prev_phase = -1;
    s_tris_peak = s_draws_peak = 0;
    s_shot_catch = s_shot_fight = 0;
    s_filled = 0;
    g_fuzz = test_get_int("fuzz", 0);
    g_fuzz_rng.s = setup->seed * 2246822519u + 3266489917u;
    memset(g_bot_offline, 0, sizeof g_bot_offline);
    s_pause_at = test_get_int("pause_at", 0);
    g_pause_step = s_pause_n = 0;
    s_disc_at = test_get_int("disconnect_at", 0);
    s_disc_len = test_get_int("disconnect_for", 300);
    s_disc_auto_seen = false;
    for (int i = 0; i < MAX_ANGLERS; i++) s_drag_loop[i] = s_reel_loop[i] = -1;

    s_prev_time = world_time();
    world_set_time_now(TIME_MORNING);      // the water bakes in the pier's shade
    audio_ambience(AMB_PIER, false);
    audio_ambience_volume(0.7f);
    // the onlookers' ring runs across the back of the deck, well behind the anglers and their gear
    world_life_focus(v3(PIER_CX, DECK_Y, STAND_Z), 6.4f);
    log_load();

    // cpus come from the guests, the player's own miis first
    for (int i = 0; i < MAX_ANGLERS; i++) {
        int gi = (int)((setup->seed + i * 7u) % (u32)maxi_guest());
        if (peb_guest_count() > 0) s_cpu_peb[i] = *peb_guest(gi);
        if (i < g_set.count && !g_set.human[i] && !is_guest(&g_set.peb[i]) && peb_guest_count() > 0) g_set.peb[i] = *peb_guest(gi);
    }
    fish_init(setup->seed);
    water_init();
    art_init();
    g_ladder = g_set.count == 1 && g_variant == VAR_REQUESTS && test_get_int("ladder", 1) != 0;
    if (!g_ladder && g_variant == VAR_REQUESTS) g_variant = VAR_HAUL;
    if (g_ladder) {
        s_stage0 = clampi(test_get_int("stage", 1) - 1, 0, N_REQUESTS - 1);
        s_tries = LADDER_TRIES;
        stage_begin(s_stage0, true);
    } else {
        g_nang = g_set.count;
        anglers_init(&g_set, -1);
        fish_spawn_round(true);
    }
    camera_setup();
    onlookers_setup();
    Camera cut = cut_view();
    water_shade(&cut);
    s_gallery = test_get_int("fishgallery", 0);
    test_log("reel: %d anglers, cpu skill %d, seed %u, variant %d%s, log %d species", g_nang, setup->cpu_skill, (unsigned)setup->seed, g_variant,
             g_ladder ? ", ladder" : "", log_species_count());
    for (int i = 0; i < g_nang; i++)
        test_log("reel slot %d: %s %s skill %d style %s", i, peb_of(i)->name, g_ang[i].human ? "human" : "cpu", g_ang[i].skill, STYLE_NAME[g_ang[i].style]);
}

// ---------------------------------------------------------------- autotest

static void log_summary(void) {
    test_exempt_frame();
    for (int i = 0; i < g_nang; i++) {
        Angler* A = &g_ang[i];
        test_log("reel stats slot %d %s skill=%d style=%s: score=%d catches=%d kg=%.2f casts=%d bites=%d takes=%d strikes=%d missed=%d early=%d snaps=%d "
                 "thrown=%d junk=%d twitches=%d stolen=%d fight=%.1fs wait=%.1fs auto=%.1fs",
                 i, A->human ? "human" : "cpu", A->skill, STYLE_NAME[A->style], A->score, A->catches, A->kg, A->casts, A->bites, A->takes, A->strikes,
                 A->missed, A->early, A->snaps, A->thrown, A->junk, A->twitch_total, A->stolen, A->fight_total, A->wait_total, A->auto_time);
    }
    int first = -1, second = -1;
    for (int i = 0; i < g_nang; i++)
        if (first < 0 || g_ang[i].score > g_ang[first].score) first = i;
    for (int i = 0; i < g_nang; i++)
        if (i != first && (second < 0 || g_ang[i].score > g_ang[second].score)) second = i;
    test_log("reel fun: anglers=%d scores=%d,%d,%d,%d margin=%d lead_changes=%d catches=%d junk=%d lost=%d rare=%d winner_style=%s winner_human=%d",
             g_nang, g_ang[0].score, g_ang[1].score, g_ang[2].score, g_ang[3].score, second >= 0 ? g_ang[first].score - g_ang[second].score : 0, s_lead_changes,
             s_catch_total, s_junk_total, s_lost_total, s_rare_total, first >= 0 ? STYLE_NAME[g_ang[first].style] : "-", first >= 0 ? g_ang[first].human : 0);
    test_log("reel budget: tris_peak=%u draws_peak=%u", (unsigned)s_tris_peak, (unsigned)s_draws_peak);
    if (g_ladder) test_log("reel ladder result: filled=%d reached=%d", s_filled, g_stage + 1);
    if (s_pause_at > 0) test_expect(g_pause_step == 4, "pause script stopped at step %d", g_pause_step);
    if (s_disc_at > 0)
        test_expect(s_disc_auto_seen && !g_ang[0].autop, "disconnect: cpu cover %s, back in control %s", s_disc_auto_seen ? "ok" : "missing",
                    g_ang[0].autop ? "no" : "yes");
}

static void pause_script_draw(void) {
    if (g_pause_step != 2 || gfx_frame_count() == s_upd_frame) return;
    s_pause_n++;
    if (s_pause_n == 3) test_shot("paused");
    if (s_pause_n == 40) sim_hold(g_ang[0].pad, 0);
    if (s_pause_n == 42) {
        sim_hold(g_ang[0].pad, BTN_PLUS);
        g_pause_step = 3;
    }
}

static void watch_remote(int i) {
    Angler* A = &g_ang[i];
    if (!A->human) return;
    bool lost = !g_pad[A->pad].connected;
    A->lost_t = lost ? A->lost_t + DT : 0;
    char msg[48];
    if (!A->autop && A->lost_t > 0.5f) {
        A->autop = true;
        A->intent = 0;
        snprintf(msg, sizeof msg, "P%d disconnected. CPU is covering.", i + 1);
        announce(msg, C_ACCENT);
    } else if (A->autop && !lost) {
        A->autop = false;
        snprintf(msg, sizeof msg, "P%d reconnected", i + 1);
        announce(msg, C_ACCENT);
    }
    if (A->autop && g_phase == PH_PLAY) A->auto_time += DT;
}

static void scripts_update(void) {
    if (!test_active()) return;
    Angler* A = &g_ang[0];
    if (s_pause_at > 0 && A->bot && g_phase == PH_PLAY) {
        if (g_pause_step == 0 && s_play_frames >= s_pause_at) {
            g_pause_step = 1;
            s_clock_at_pause = g_clock;
        }
        if (g_pause_step == 3) {
            test_expect(fabsf(g_clock - s_clock_at_pause) < 3.5f * DT, "clock moved while paused (%.3f -> %.3f)", s_clock_at_pause, g_clock);
            test_log("reel pause: resumed at clock %.2f", g_clock);
            g_pause_step = 4;
        }
    }
    if (g_phase != PH_PLAY) return;
    if (s_disc_at > 0 && A->human) {
        if (s_play_frames == s_disc_at) {
            sim_hold(A->pad, 0);
            sim_connect(A->pad, false);
            g_bot_offline[0] = true;
            test_log("reel disconnect: pad %d dropped", A->pad);
        }
        if (s_play_frames == s_disc_at + 60) test_shot("disconnected_cpu_covering");
        if (s_play_frames == s_disc_at + s_disc_len) {
            sim_connect(A->pad, true);
            g_bot_offline[0] = false;
            test_log("reel disconnect: pad %d back (cpu covered %.1fs)", A->pad, A->auto_time);
        }
        if (A->autop) s_disc_auto_seen = true;
    }
}

static void checks(void) {
    if (!test_active()) return;
    u32 tris = gfx_tris_last_frame(), draws = gfx_draws_last_frame();
    if (tris > s_tris_peak) s_tris_peak = tris;
    if (draws > s_draws_peak) s_draws_peak = draws;
    test_expect(g_time > s_prev_total, "match time went backwards");
    if (g_phase == PH_PLAY && s_prev_phase == PH_PLAY) test_expect(g_clock >= s_prev_clock, "play clock not monotonic");
    int live = 0, hooked = 0;
    for (int i = 0; i < MAX_FISH; i++) {
        Fish* f = &g_fish[i];
        if (!f->live) continue;
        live++;
        test_expect(!bad_f(f->p.x) && !bad_f(f->p.y) && !bad_f(f->p.z) && !bad_f(f->yaw), "fish %d state is nan", i);
        if (f->state != F_LANDED && f->state != F_LEAVE)
            test_expect(f->p.x >= WATER_X0 - 2.5f && f->p.x <= WATER_X1 + 2.5f && f->p.z >= RAIL_Z && f->p.z <= WATER_Z1 + 4, "fish %d (sp %d state %d lure %d) left the water at %.2f %.2f",
                        i, f->sp, f->state, f->lure, f->p.x, f->p.z);
        if (f->state == F_HOOKED) {
            hooked++;
            test_expect(f->lure >= 0 && f->lure < g_nang && g_ang[f->lure].fish == i, "hooked fish %d has no angler", i);
        }
        test_digest_f32(f->p.x);
        test_digest_f32(f->p.z);
        test_digest_u32(f->sp | (u32)f->state << 8);
    }
    int fighting = 0;
    for (int i = 0; i < g_nang; i++) {
        Angler* A = &g_ang[i];
        test_expect(!bad_f(A->tension) && !bad_f(A->lure.x) && !bad_f(A->lure.z) && !bad_f(A->power), "angler %d state is nan", i);
        test_expect(A->tension >= 0 && A->tension <= 1.45f, "angler %d tension %.2f out of range", i, A->tension);
        test_expect(A->score >= 0, "angler %d score negative", i);
        if (A->st == A_FIGHT) {
            fighting++;
            test_expect(A->fish >= 0 && g_fish[A->fish].live, "angler %d fights a ghost", i);
        }
        test_digest_f32(A->lure.x);
        test_digest_f32(A->lure.z);
        test_digest_u32((u32)A->score | (u32)A->st << 24);
    }
    test_expect(fighting == hooked, "fights %d vs hooked fish %d", fighting, hooked);
    test_expect(live <= MAX_FISH, "fish count");
    test_digest_u32(g_rr.s);
    test_digest_u32((u32)g_phase);
    s_prev_total = g_time;
    s_prev_clock = g_clock;
    s_prev_phase = g_phase;

    if (g_phase == PH_INTRO && g_pt > 1.4f && g_pt <= 1.4f + DT) test_shot("intro");
    if (g_phase == PH_PLAY) {
        static const int at[] = {4, 20, 45, 80};
        static const char* nm[] = {"early", "waiting", "mid", "frenzy"};
        for (int k = 0; k < 4; k++)
            if (s_play_frames == at[k] * 60) {
                test_shot(nm[k]);
                test_log("reel t=%ds tris=%u draws=%u fish=%d scores=%d %d %d %d", at[k], (unsigned)tris, (unsigned)draws, live, g_ang[0].score, g_ang[1].score,
                         g_ang[2].score, g_ang[3].score);
                int by_hab[HAB_COUNT] = {0}, by_st[9] = {0};
                for (int q = 0; q < MAX_FISH; q++)
                    if (g_fish[q].live) {
                        by_hab[habitat_at(g_fish[q].p.x, g_fish[q].p.z)]++;
                        by_st[g_fish[q].state]++;
                    }
                test_log("reel fish: pilings=%d weed=%d sandbar=%d channel=%d open=%d | cruise=%d notice=%d inspect=%d nibble=%d take=%d hooked=%d flee=%d", by_hab[0],
                         by_hab[1], by_hab[2], by_hab[3], by_hab[4], by_st[0], by_st[1], by_st[2], by_st[3], by_st[4], by_st[5], by_st[6]);
            }
        if (fighting && s_shot_fight == 0) s_shot_fight = 50;
    }
    if (s_shot_fight > 1 && --s_shot_fight == 1) test_shot("fight");
    if (s_shot_catch > 1 && --s_shot_catch == 1) test_shot("catch");
    if (g_phase == PH_FINISH && g_pt > 0.8f && g_pt <= 0.8f + DT) test_shot("finish");
    if (g_phase == PH_TALLY && g_pt > 2.4f && g_pt <= 2.4f + DT) test_shot("tally");
}

// ---------------------------------------------------------------- audio loops

static void audio_loops(void) {
    float tens = 0;
    for (int i = 0; i < g_nang; i++) {
        Angler* A = &g_ang[i];
        bool fight = A->st == A_FIGHT;
        // a player hears their own line over the rivals'
        float pan = pan_of(A->at.x), own = A->human ? 1.0f : 0.45f;
        // the drag sings as line goes out; the reel ticks as it comes in
        float dv = fight ? A->give * (0.4f + 0.6f * A->tension) : 0;
        float rv = (fight ? A->reel : 0) + (A->st == A_RETRIEVE ? 0.8f : 0) + (A->st == A_WAIT && A->move_t > 0 ? 0.5f : 0);
        if (dv > 0.02f && s_drag_loop[i] < 0) s_drag_loop[i] = sfx_loop(SFX_LINE_ZIP, 0, 1);
        if (s_drag_loop[i] >= 0) sfx_loop_set(s_drag_loop[i], dv * 0.5f * own, 0.85f + 0.5f * A->tension, pan);
        if (rv > 0.02f && s_reel_loop[i] < 0) s_reel_loop[i] = sfx_loop(SFX_REEL_CLICK, 0, 1);
        if (s_reel_loop[i] >= 0) sfx_loop_set(s_reel_loop[i], minf(rv, 1.0f) * 0.42f * own, (A->st == A_RETRIEVE ? 1.5f : 1.0f) + 0.2f * A->tension, pan);
        if (fight && A->tension > 0.86f && fmodf(g_time + i * 0.3f, 0.5f) < DT) sfx_play(SFX_ROD_CREAK, (0.35f + 0.3f * (A->tension - 0.86f) * 4) * own, 0.9f, pan);
        // the line near breaking thrums in the hand
        if (fight && A->tension > 0.88f && fmodf(g_time + i * 0.1f, 0.25f) < DT) rumble(i, 2);
        if (fight) tens = maxf(tens, saturate((A->tension - 0.3f) * 1.4f));
    }
    // the urgent layer rides on the biggest fight on the pier and the frenzy
    float layer = maxf(tens * 0.85f, g_frenzy ? 0.75f : 0.0f);
    music_set_layer(layer);
}

static void audio_loops_stop(void) {
    for (int i = 0; i < MAX_ANGLERS; i++) {
        if (s_drag_loop[i] >= 0) sfx_stop(s_drag_loop[i]);
        if (s_reel_loop[i] >= 0) sfx_stop(s_reel_loop[i]);
        s_drag_loop[i] = s_reel_loop[i] = -1;
    }
}

// ---------------------------------------------------------------- update

static void end_play(void) {
    g_phase = PH_FINISH;
    g_pt = 0;
    sfx_play(SFX_WHISTLE, 0.8f, 1.0f, 0);
    angler_retrieve_all();
    music_finish();
}

// a request missed costs one of the three tries and starts it over; the last one ends the run
static void request_failed(void) {
    s_tries--;
    test_log("reel ladder: request %d missed, %d tries left", g_stage + 1, s_tries);
    if (s_tries <= 0 || test_get_int("ladder_one", 0)) end_play();
    else {
        g_phase = PH_RETRY;
        g_pt = 0;
        sfx_play(SFX_AWW, 0.5f, 1.0f, 0);
        angler_retrieve_all();
    }
    angler_let_go(0);
}

static void request_done(void) {
    s_filled++;
    s_ann_t = 99;
    g_phase = PH_CLEAR;
    g_pt = 0;
    sfx_play(SFX_FANFARE, 0.8f, 1.0f, 0);
    world_life_react(LIFE_CHEER);
    angler_retrieve_all();
    test_log("reel ladder: request %d filled at %.1fs", g_stage + 1, g_clock);
}

static bool all_idle(void) {
    for (int i = 0; i < g_nang; i++)
        if (angler_busy(i)) return false;
    return true;
}

static bool update(void) {
    if (s_gallery) {
        g_time += DT;
        int f = (int)(g_time * 60);
        if (f % 40 == 20) test_shot("gallery");
        return f >= 40 * 4;
    }
    pf_begin();
    g_time += DT;
    g_pt += DT;
    s_ann_t += DT;
    s_upd_frame = gfx_frame_count();
    for (int i = 0; i < g_nang; i++) watch_remote(i);
    // a cast let go of in the pause menu is called off, not thrown
    if (match_resumed())
        for (int i = 0; i < g_nang; i++) {
            Angler* A = &g_ang[i];
            if (A->human && !A->autop && A->st == A_CHARGE && !(g_pad[A->pad].held & BTN_A)) A->st = A_READY, A->st_t = 0;
        }
    scripts_update();
    bool live = g_phase == PH_PLAY;
    // hit-pause: a strike or a big landing holds the water still for a few frames
    if (s_freeze > 0) {
        s_freeze--;
        for (int i = 0; i < g_nang; i++) angler_latch(i);
        checks();
        return false;
    }
    for (int i = 0; i < g_nang; i++) angler_update(i, live);
    fish_update();
    art_update();
    for (int k = 0; k < MAX_RINGS; k++)
        if (g_ring[k].age < g_ring[k].life) g_ring[k].age += DT;
    audio_loops();

    switch (g_phase) {
        case PH_INTRO:
            if (g_pt >= (!reel_first_intro() ? 2.2f : INTRO_FRONT + INTRO_TIME)) {
                g_phase = PH_PLAY;
                g_pt = 0;
                if (!reel_first_intro()) sfx_play(SFX_COUNT_GO, 0.9f, 1.0f, 0);
            }
            break;
        case PH_PLAY: {
            g_clock += DT;
            s_play_frames++;
            float left = match_limit() - g_clock;
            if (!g_ladder && !g_frenzy && left <= FRENZY_AT) {
                g_frenzy = true;
                announce("Feeding frenzy!", rgb(232, 120, 52));
                fish_frenzy();
                sfx_play(SFX_BELL, 0.8f, 1.0f, 0);
                for (int i = 0; i < g_nang; i++) rumble(i, 8);
            }
            if (!s_last10 && left <= 10) {
                s_last10 = true;
                music_rush(true);
            }
            if (g_ladder) {
                if (g_req_progress >= REQUESTS[g_stage].count) {
                    request_done();
                    break;
                }
                if (g_req_fail) {
                    announce("The regulars got there first", rgb(214, 104, 46));
                    request_failed();
                    break;
                }
            }
            if (g_clock >= match_limit()) {
                g_clock = match_limit();
                // a fish hooked before the horn can still fill the request
                bool on_line = g_ang[0].st == A_FIGHT || g_ang[0].st == A_LAND;
                if (!g_ladder) end_play();
                else if (on_line && s_over_t < OVERTIME) {
                    if (s_over_t <= 0) announce("Last fish on the line", C_ACCENT);
                    s_over_t += DT;
                } else {
                    s_ann_t = 99;
                    request_failed();
                }
            }
            break;
        }
        case PH_RETRY:
            if (g_pt >= 2.4f && (all_idle() || g_pt > 5)) stage_begin(g_stage, false);
            break;
        case PH_CLEAR:
            if (g_pt >= 2.4f && (all_idle() || g_pt > 5)) {
                // ladder_one=1 (autotest) checks a single request on its own
                if (g_stage + 1 < N_REQUESTS && !test_get_int("ladder_one", 0)) stage_begin(g_stage + 1, false);
                else {
                    g_phase = PH_FINISH;
                    g_pt = 0;
                }
            }
            break;
        case PH_FINISH: {
            // a fish hooked before the horn may still be landed, and one in the air always is
            bool landing = false, fighting = false;
            for (int i = 0; i < g_nang; i++) {
                landing |= g_ang[i].st == A_LAND || g_ang[i].st == A_SHOW;
                fighting |= g_ang[i].st == A_FIGHT;
            }
            if (g_pt >= FINISH_TIME && fighting && s_over_t <= 0) {
                s_over_t = 1;
                announce("Last fish on the line", C_ACCENT);
            }
            if (g_pt >= FINISH_TIME && (all_idle() || (g_pt >= FINISH_TIME + OVERTIME && !landing))) {
                g_phase = PH_TALLY;
                g_pt = 0;
                for (int i = 0; i < g_nang; i++) angler_weigh_in(i);
                sfx_play(SFX_FANFARE, 0.8f, 1.0f, 0);
                world_life_react(LIFE_APPLAUSE);
                audio_loops_stop();
                s_ann_t = 99;
                log_store();
            }
            break;
        }
        case PH_TALLY:
            if (g_pt >= TALLY_TIME) {
                if (test_active()) log_summary();
                return true;
            }
            break;
        default: return true;
    }
    s_shake = approach(s_shake, 0, 8.0f);
    checks();
    pf_mark(PF_UPDATE);
    if (s_play_frames > 0 && s_play_frames % 600 == 0 && g_phase == PH_PLAY) pf_report();
    return false;
}

// ---------------------------------------------------------------- drawing

bool reel_front_view(void) {
    bool first = reel_first_intro();
    return (g_phase == PH_INTRO && first && g_pt < INTRO_FRONT) || g_phase == PH_TALLY;
}

static void camera_for_frame(Camera* c) {
    V3 eye = s_vplay.eye, tgt = s_vplay.target;
    float fov = s_vplay.fovy;
    bool first = reel_first_intro();
    float k = maxf(1.0f, (16.0f / 9.0f) / (UI_W / 480.0f));
    // seen from the water, one angler alone stands in the middle
    float ax = g_nang == 1 || (g_ladder && g_phase == PH_TALLY) ? g_ang[0].at.x - PIER_CX : 0;
    if (g_phase == PH_INTRO && first && g_pt < INTRO_FRONT) {
        // the opening: from the water, the anglers at the rail with the island behind them
        float u = ease_out_cubic(saturate(g_pt / INTRO_FRONT));
        // three in a row: from the usual side the far lamps would stand on two of their heads
        float x0 = g_nang == 3 ? -1.8f : 2.2f, x1 = g_nang == 3 ? -0.4f : 0.8f;
        eye = v3_lerp(v3(PIER_CX + ax + x0, 3.8f, 45.3f + 8.2f * k), v3(PIER_CX + ax + x1, 3.5f, 45.3f + 6.8f * k), u);
        tgt = v3(PIER_CX + ax, 2.35f, 44.4f);
        fov = 44;
    } else if (g_phase == PH_INTRO && first) {
        // then over their shoulders, settling onto the water for the countdown
        eye = v3_lerp(cut_view().eye, eye, ease_out_cubic(saturate((g_pt - INTRO_FRONT) / 1.2f)));
    } else if (g_phase == PH_TALLY) {
        // back out on the water for the weigh-in, everyone holding up their best
        float u = ease_out_cubic(saturate(g_pt / 2.0f));
        // high enough to see everyone's fish over the rail
        eye = v3_lerp(v3(PIER_CX + ax - 0.8f, 4.1f, 45.3f + 7.6f * k), v3(PIER_CX + ax, 4.3f, 45.3f + 6.8f * k), u);
        tgt = v3(PIER_CX + ax, 1.95f, 44.4f);
        // then in on whoever brought the most ashore: under the hat's brim, just over the rail
        int w = -1;
        for (int i = 0; i < g_nang; i++) if (reel_place(i) == 1) w = w < 0 ? i : g_nang;
        if (!g_ladder && g_nang > 1 && w < g_nang) {
            float in = ease_in_out(saturate((g_pt - 1.5f) / 1.2f)), x = g_ang[w].at.x, lean = x < PIER_CX + 1.0f ? 0.7f : -0.7f;
            // from the middle, a lamp of the far rail would grow out of the head of whoever stands at the end
            if (fabsf(x - PIER_CX) > 3.5f) lean *= -0.45f;
            eye = v3_lerp(eye, v3(x + lean, 3.0f, 47.7f), in);
            tgt = v3_lerp(tgt, v3(x, 2.25f, 44.0f), in);
        }
        // the log panel takes the right half
        if (g_ladder) {
            eye.x += 1.9f;
            tgt.x += 1.9f;
            eye.z += 0.6f;
        }
        fov = 44;
    }
    // alone on the pier, the camera leans in to admire a catch held up overhead
    if (g_nang == 1 && g_ang[0].st == A_SHOW && g_ang[0].fish >= 0 && !sp_junk(g_fish[g_ang[0].fish].sp) && g_phase != PH_TALLY) {
        float st = g_ang[0].st_t;
        float u = smoothstep(0.0f, 0.4f, st) * (1.0f - smoothstep(1.0f, 1.35f, st));
        V3 f = g_fish[g_ang[0].fish].p;
        eye = v3_lerp(eye, v3(f.x + 0.4f, f.y + 0.9f, f.z - 3.6f), u * 0.7f);
        tgt = v3_lerp(tgt, f, u * 0.75f);
    }
    float sh = s_shake * 0.05f * gfx_sway();
    eye = v3_add(eye, v3(sinf(g_time * 71) * sh, cosf(g_time * 63) * sh, 0));
    c->eye = eye;
    c->target = tgt;
    c->up = v3(0, 1, 0);
    c->fovy = fov;
    c->znear = 0.2f;
    c->zfar = 900.0f;
    // looking back at the pier, the island's own sea belongs in the shot
    g_under_view = !reel_front_view();
}

// for the weigh-in everyone steps back from the rail, so it does not cut across their fish
static V3 stand_of(int i) { return v3(g_ang[i].at.x, DECK_Y, g_ang[i].at.z - (g_phase == PH_TALLY ? 1.1f : 0)); }

static void peb_mtx(int i, Mtx w) {
    mtx_trs(w, stand_of(i), g_phase == PH_TALLY ? g_ang[i].yaw : angler_yaw(i), v3(PEB_SCALE, PEB_SCALE, PEB_SCALE));
}

static PebPose pose_of(int i) {
    const Angler* A = &g_ang[i];
    PebPose pose = A->pose;
    if (g_phase == PH_TALLY) {
        // the weigh-in: everyone with a fish holds up their best, and whoever won hops with it
        bool has = A->best_sp >= 0, won = has && (g_ladder || reel_place(i) == 1) && g_pt > 2.2f;
        pose.anim = won ? PEB_CHEER : PEB_IDLE;
        pose.lean = 0;
        pose.face = has ? FACE_GRIN : FACE_AUTO;
        pose.t = g_pt + i * 0.3f;
        if (has) angler_hold(i, held_len(A->best_len10 * 0.1f), won ? 0.05f : 0, &pose);
    } else if (A->st == A_SHOW && A->fish >= 0) {
        const Fish* f = &g_fish[A->fish];
        // lifted clear of the rail on the way round, let go into the bucket at the end
        angler_hold(i, held_len(f->len), 0.2f * sinf(PI_F * saturate(A->show)), &pose);
        float toss = saturate((A->st_t - show_len(f->sp) + SHOW_TOSS) / SHOW_TOSS);
        for (int h = 0; h < 2; h++) pose.hand_w[h] = 1.0f - smoothstep(0.3f, 0.9f, toss);
        pose.face = sp_junk(f->sp) ? FACE_SAD : FACE_GRIN;
    } else {
        Mtx w;
        peb_mtx(i, w);
        angler_hands(i, w, &pose);
    }
    return pose;
}

static void draw_shadow_casters(void) {
    for (int i = 0; i < g_nang; i++) {
        Mtx w;
        peb_mtx(i, w);
        s_peb_shadow[i] = gfx_shadow_begin(v3_add(stand_of(i), v3(0, 0.9f, 0.3f)), 1.7f);
        if (s_peb_shadow[i] < 0) continue;
        PebPose pose = pose_of(i);
        peb_draw(peb_of(i), &pose, w);
        art_draw_gear(i);
        gfx_shadow_end();
    }
}

static void draw_anglers(void) {
    for (int i = 0; i < g_nang; i++) {
        Mtx w;
        peb_mtx(i, w);
        PebPose pose = pose_of(i);
        peb_draw(peb_of(i), &pose, w);
        if (s_peb_shadow[i] >= 0) gfx_shadow_cast(s_peb_shadow[i], DECK_Y + 0.002f, 0.45f);
        else gfx_shadow_blob(stand_of(i), 0.45f, 0.5f);
    }
}

static void draw(void) {
    if (s_gallery) {
        Camera c = {v3(PIER_CX, 3.4f, 52.0f), v3(PIER_CX, 2.9f, 45.0f), {0, 1, 0}, 42, 0.2f, 900};
        g_under_view = false;
        gfx_camera(&c);
        world_draw_sky();
        world_draw_island();
        world_draw_sea(0);
        art_draw_gallery(((int)(g_time * 60) / 40) % 4);
        return;
    }
    if (test_active()) pause_script_draw();
    pf_begin();
    s_pf_n++;
    draw_shadow_casters();
    pf_mark(PF_CASTERS);
    Camera c;
    camera_for_frame(&c);
    gfx_camera(&c);
    world_draw_sky();
    world_draw_island();
    art_draw_boat();
    pf_mark(PF_WORLD);
    water_draw_under();
    art_draw_fish_shadows();
    for (int i = 0; i < g_nang; i++) art_draw_float(i);
    pf_mark(PF_UNDER);
    water_draw_surface();
    if (!g_under_view) world_draw_sea(0);
    if (!g_under_view && g_phase == PH_INTRO) {
        // the opening shot looks the other way: the water behind it is made ready for the cut
        Camera cut = cut_view();
        water_shade(&cut);
    }
    pf_mark(PF_SURFACE);
    art_draw_fish_all();
    pf_mark(PF_FISH);
    water_draw_decor();
    water_draw_over();
    pf_mark(PF_OVER);
    art_draw_props();
    draw_anglers();
    pf_mark(PF_PEBS);
    for (int i = 0; i < g_nang; i++) art_draw_gear(i);
    if (g_phase == PH_TALLY) art_draw_trophies(g_pt);
    else art_draw_held();
    art_draw_gulls();
    pf_mark(PF_GEAR);
    fx_draw();
    pf_mark(PF_FX);
    hud_draw_play();
    pf_mark(PF_HUD);
}

// ---------------------------------------------------------------- results

static void results(MatchResult* r) {
    r->record_score = -1;
    if (g_ladder) {
        snprintf(r->stat_name, sizeof r->stat_name, "Requests");
        r->score[0] = s_filled;
        snprintf(r->label[0], sizeof r->label[0], "%d of %d", s_filled, N_REQUESTS);
        if (g_set.human[0] && g_ang[0].auto_time < 3.0f) r->record_score = s_filled;
        return;
    }
    snprintf(r->stat_name, sizeof r->stat_name, g_variant == VAR_TROPHY ? "Best fish" : "Haul");
    for (int i = 0; i < g_set.count; i++) {
        Angler* A = &g_ang[i];
        int s = g_variant == VAR_TROPHY ? A->best_pts : A->score;
        r->score[i] = s;
        char p[16];
        fmt_int(p, sizeof p, s);
        snprintf(r->label[i], sizeof r->label[i], "%s pts", p);
    }
}

static void format_score(int score, char* out, int out_size) { snprintf(out, out_size, "%d of %d", score, N_REQUESTS); }

static void shutdown(void) {
    test_exempt_frame();
    audio_loops_stop();
    log_store();
    art_free();
    water_free();
    world_set_time(s_prev_time);
    world_life_focus(v3(0, 0, 0), 0);
    audio_ambience_volume(1.0f);
    audio_ambience(AMB_NONE, false);
    music_set_layer(0);
    g_under_view = true;
    for (int i = 0; i < g_nang; i++)
        if (g_ang[i].bot) sim_hold(g_ang[i].pad, 0);
}

// the hud reads these
int reel_ann(const char** text, GXColor* col, float* t) {
    *text = s_ann;
    *col = s_ann_col;
    *t = s_ann_t;
    return s_ann[0] != 0;
}
int reel_filled(void) { return s_filled; }
int reel_leader(void) { return leader(); }
int reel_tries(void) { return s_tries; }

static void icon(float cx, float cy, float size, float t) { hud_draw_icon(cx, cy, size, t); }

static const GameVariant VARIANTS[] = {
    {"The Requests", "Twelve challenges from the pier regulars.", 1, 1},
    {"Biggest Haul", "Ninety seconds. Heavy, rare fish score most.", 1, 4},
    {"Trophy Fish", "Only your single best fish counts.", 2, 4},
    {NULL, NULL, 0, 0},
};

const GameDef game_reel = {
    "reel",
    "Reel Deal",
    "Morning off the end of the pier. Read the water, play the fish.",
    {"[PTR] [A] Aim, hold and release to cast", "[A] Strike as the float sinks", "[A] Reel in, but let it run when it pulls", "[B] Bring the bait back in"},
    {38, 132, 150, 255},
    MUS_REEL,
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
    .goal = "Catch fish for points. Most points when the clock runs out wins.",
    .goal_solo = "Catch what the pier regulars ask for, or go for the biggest haul.",
};
