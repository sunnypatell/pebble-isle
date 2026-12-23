// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// paint panic: run, lob, dash-steal, encircle and burst to own the most plaza floor;
// a single participant plays the challenge ladder instead
#include "paint.h"
#include "../../core/audio.h"
#include "../../core/crowd.h"
#include "../../core/draw2d.h"
#include "../../core/fx.h"
#include "../../core/hud.h"
#include "../../core/input.h"
#include "../../core/labels.h"
#include "../../core/test.h"
#include "../../core/world.h"

#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <stdlib.h>

PaintGame g_pg;
float g_arena_yaw, g_arena_c = 1, g_arena_s;
float g_prof[PF_COUNT];
static float s_prof_max[PF_COUNT];
static const char* PF_NAME[PF_COUNT] = {"ai", "nav", "step", "splat", "bombs", "upload", "loop", "draw"};
u64 prof_now(void) { return gettime(); }
void prof_add(int k, u64 t0) { g_prof[k] += ticks_to_microsecs(gettime() - t0) / 1000.0f; }
#define G g_pg

#define CHARGE_CELLS 9000.0f
#define TALLY_RISE   0.5f
#define TALLY_BARS   0.7f
#define HERO_AT      0.6f    // after the winner is out, the floor stays in view this long
#define HERO_IN      0.9f
#define HERO_HOLD    1.7f
#define NAVY         rgb(22, 30, 50)
#define CORAL        rgb(255, 94, 87)

static inline V3 W(float x, float y, float z) { return arena_to_world(G.org, x, y, z); }
// effects are written in arena units. gravity stays the world's, so speeds shrink with the root
#define FX_V 0.775f
static void fxs(FxKind k, V3 at, V3 vel, GXColor c, float size, float life) { fx_spawn(k, at, v3_scale(vel, FX_V), c, size * ARENA_S, life); }
static void fxb(FxKind k, V3 at, int n, float speed, GXColor c, float size) { fx_burst(k, at, n, speed * FX_V, c, size * ARENA_S); }
static inline float dist2(float ax, float az, float bx, float bz) { return (ax - bx) * (ax - bx) + (az - bz) * (az - bz); }
static inline int maxi(int a, int b) { return a > b ? a : b; }
static inline int mini(int a, int b) { return a < b ? a : b; }

static int s_fail_logs;
// -ffast-math folds isfinite() to true, so test the exponent bits directly
static bool finite_f(float f) { union { float f; u32 u; } v = {f}; return (v.u & 0x7f800000u) != 0x7f800000u; }
#define EXPECT(cond, ...) do { if (!(cond) && s_fail_logs < 12) { s_fail_logs++; test_expect(false, __VA_ARGS__); } } while (0)

// ---------------------------------------------------------------- the challenge ladder

enum { L_OPEN, L_PLAZA, L_MARKET, L_GARDEN };
const Stage LADDER[LADDER_LEN] = {
    {"First Coat", "Run to paint. Your trail claims the floor.", 30, 22, false, L_OPEN, 0, {0}, {0}, 0, 1.0f},
    {"Long Throw", "Lob paint bombs to cover ground fast.", 30, 28, false, L_PLAZA, 0, {0}, {0}, 0, 1.0f},
    {"Lasso", "Run a tight loop: everything inside turns your color.", 35, 33, false, L_OPEN, 0, {0}, {0}, 0, 1.0f},
    {"Rush Hour", "Pickups everywhere. Make them count.", 25, 34, false, L_MARKET, 0, {0}, {0}, 0, 0.35f},
    {"Rookie", "Your first rival. Out-paint them.", 45, 40, true, L_PLAZA, 1, {ARCH_PAINTER}, {0}, 0, 1.0f},
    {"Brawler", "Dash through a rival to steal what they carry.", 45, 44, true, L_OPEN, 1, {ARCH_BRAWLER}, {0}, 0, 0.8f},
    {"Long Shots", "A sniper picks you off from range. Keep moving.", 45, 50, true, L_MARKET, 1, {ARCH_SNIPER}, {0}, 0, 1.0f},
    {"Lasso Duel", "Cut through their loops before they close.", 45, 30, true, L_OPEN, 1, {ARCH_LASSO}, {1}, 0, 1.0f},
    {"Two on One", "Two rivals, one plaza.", 60, 49, true, L_PLAZA, 2, {ARCH_PAINTER, ARCH_BRAWLER}, {0, 0}, 0, 1.0f},
    {"Head Start", "They got here first. Take it back.", 60, 50, true, L_GARDEN, 2, {ARCH_PAINTER, ARCH_SNIPER}, {0, 0}, 2, 1.0f},
    {"Mega Rain", "Mega Bombs keep falling, for all three of you.", 60, 22, true, L_PLAZA, 2, {ARCH_BRAWLER, ARCH_LASSO}, {0, 1}, 0, 0.4f},
    {"Full House", "Three rivals, three styles.", 75, 20, true, L_PLAZA, 3, {ARCH_PAINTER, ARCH_BRAWLER, ARCH_SNIPER}, {0, 1, 0}, 0, 1.0f},
    {"Short Fuse", "Forty seconds, two rivals.", 40, 20, true, L_MARKET, 2, {ARCH_BRAWLER, ARCH_SNIPER}, {1, 0}, 0, 1.0f},
    {"Comeback", "Way behind from the whistle. Turn it around.", 60, 20, true, L_GARDEN, 2, {ARCH_LASSO, ARCH_PAINTER}, {1, 1}, 2, 1.0f},
    {"Champion", "Three sharp rivals, all at once. Win it.", 75, 18, true, L_PLAZA, 3, {ARCH_BRAWLER, ARCH_SNIPER, ARCH_LASSO}, {1, 1, 1}, 0, 1.0f},
};

// ---------------------------------------------------------------- helpers

static float pan_of(float x, float z) {
    float ux, uy;
    if (gfx_project(W(x, 0, z), &ux, &uy)) return clampf((ux - UI_W * 0.5f) / (UI_W * 0.5f), -1, 1) * 0.7f;
    return 0;
}

static bool is_human(int i) { return G.setup.human[i]; }
static void rumble(int i, int frames) { if (is_human(i)) input_rumble(G.setup.pad[i], frames); }
static void face(Player* p, PebFace f, float t) { p->face = f; p->face_t = t; }

// only what a person did or suffered is called out: what two cpus do to each other shows on the floor
static Callout* new_callout(int owner, float x, float z) {
    Callout* c = G.calls[owner];
    if (c[0].alive) {
        c[1] = c[0];
        c[1].age = maxf(c[1].age, 0.95f);
    }
    c[0] = (Callout){.alive = true, .owner = owner, .x = x, .z = z};
    return &c[0];
}

// rapid gains merge into a single rising "+x.x%"
static void call_gain(int owner, float x, float z, float pct) {
    Callout* c = &G.calls[owner][0];
    if (!is_human(owner)) return;
    if (c->alive && c->age < 0.5f) c->gain += pct;
    else if (pct >= 0.5f) new_callout(owner, x, z)->gain = pct;
}

// other: whoever it was done to, -1 for nobody
static void call_event(int owner, int other, float x, float z, const char* text, float gain) {
    if (!is_human(owner) && (other < 0 || !is_human(other))) return;
    Callout* c = &G.calls[owner][0];
    // the bomb that hit someone also painted: one line says both
    if (!(c->alive && c->age < 0.12f && !c->text)) c = new_callout(owner, x, z);
    c->text = text;
    c->gain += gain;
}

static void clamp_in_arena(float* x, float* z, float margin) {
    for (int it = 0; it < 2; it++) {
        float d = arena_sdf(*x, *z);
        if (d <= -margin) return;
        const float e = 0.01f;
        float nx = arena_sdf(*x + e, *z) - arena_sdf(*x - e, *z), nz = arena_sdf(*x, *z + e) - arena_sdf(*x, *z - e);
        float l = sqrtf(nx * nx + nz * nz);
        if (l < 1e-6f) return;
        *x -= nx / l * (d + margin);
        *z -= nz / l * (d + margin);
    }
}

static const float FOUNTAIN[3] = {40, 150, 190};
static GXColor water_color(void) { return rgb((u8)G.water[0], (u8)G.water[1], (u8)G.water[2]); }

// ---------------------------------------------------------------- layouts

static void add_ob(int kind, float x, float z, float hx, float hz, float r, float yaw, int v) {
    if (G.nobs < MAX_OBS) G.obs[G.nobs++] = (Obstacle){kind, x, z, hx, hz, r, yaw, v};
}

static void layout(int which) {
    G.nobs = 0;
    G.layout = which;
    static const int cs[4][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
    if (which != L_GARDEN) add_ob(OB_FOUNTAIN, 0, 0, 0, 0, 1.66f, 0, 0);
    // every layout repeats every 90 degrees so each start corner sees the same plaza
    for (int k = 0; k < 4; k++) {
        float c = cs[k][0], s = cs[k][1];
        float rot = k * 0.5f * PI_F;
#define RX(px, pz) ((px) * c - (pz) * s)
#define RZ(px, pz) ((px) * s + (pz) * c)
        switch (which) {
            case L_PLAZA:
                add_ob(OB_PLANTER, RX(5.4f, 2.7f), RZ(5.4f, 2.7f), 0.66f, 0.66f, 0.1f, 0, k);
                if (k % 2 == 0) add_ob(OB_CRATE, RX(2.3f, 6.5f), RZ(2.3f, 6.5f), 0.5f, 0.5f, 0.08f, rot, k);
                else add_ob(OB_BENCH, RX(2.3f, 6.5f), RZ(2.3f, 6.5f), 0.26f, 0.98f, 0.1f, k == 1 ? 0.5f * PI_F : -0.5f * PI_F, k);
                break;
            case L_MARKET:
                // a broken ring of crates: lanes into the middle, cover from long throws
                add_ob(OB_CRATE, RX(4.9f, 2.0f), RZ(4.9f, 2.0f), 0.5f, 0.5f, 0.08f, rot + 0.3f, k);
                add_ob(OB_CRATE, RX(2.0f, 4.9f), RZ(2.0f, 4.9f), 0.5f, 0.5f, 0.08f, rot - 0.2f, k + 1);
                add_ob(OB_PLANTER, RX(7.2f, 0.0f), RZ(7.2f, 0.0f), 0.66f, 0.66f, 0.1f, 0, k);
                break;
            case L_GARDEN:
                add_ob(OB_PLANTER, RX(3.1f, 3.1f), RZ(3.1f, 3.1f), 0.66f, 0.66f, 0.1f, 0, k);
                add_ob(OB_BENCH, RX(0.0f, 6.9f), RZ(0.0f, 6.9f), k % 2 ? 0.26f : 0.98f, k % 2 ? 0.98f : 0.26f, 0.1f, rot, k);
                break;
            default: break;
        }
#undef RX
#undef RZ
    }
    // the bench mesh runs along x; snap the footprint to its yaw
    for (int i = 0; i < G.nobs; i++) {
        Obstacle* o = &G.obs[i];
        if (o->kind != OB_BENCH) continue;
        bool along_z = fabsf(sinf(o->yaw)) > 0.5f;
        o->hx = along_z ? 0.26f : 0.98f;
        o->hz = along_z ? 0.98f : 0.26f;
    }
}

// ---------------------------------------------------------------- cameras

static void play_camera(Camera* c) {
    // solved so the far curb sits just under the clock and the near one just above the chips, on both aspects
    c->target = W(0, 0, 1.86f);
    c->eye = W(0, 30.57f, 27.51f);
    c->up = v3(0, 1, 0);
    c->fovy = 32;
    c->znear = 0.5f;
    c->zfar = 400;
}

static float tally_reveal_time(void) { return TALLY_RISE + TALLY_BARS + 0.1f; }

// whoever won alone, once the count is in; -1 before that and after a tie
static int lone_winner(void) {
    if (G.phase != PH_TALLY || !G.revealed || (G.winner_mask & (G.winner_mask - 1))) return -1;
    for (int i = 0; i < G.n; i++) if ((G.winner_mask >> i) & 1) return i;
    return -1;
}

// the side from which nothing and nobody on the floor stands between the winner and the camera
static float hero_angle(const Player* p) {
    static const float TRY[] = {0.4f, -0.4f, 0.0f, 0.75f, -0.75f, 1.1f, -1.1f};
    float best = -1e9f, pick = 0;
    for (int k = 0; k < ARRAY_LEN(TRY); k++) {
        float clear = 0.7f;
        for (float d = 1.0f; d < 6.5f; d += 0.5f) {
            float x = p->x + sinf(TRY[k]) * d, z = p->z + cosf(TRY[k]) * d;
            clear = minf(clear, obstacles_sdf(x, z));
            for (int i = 0; i < G.n; i++) if (i != lone_winner()) clear = minf(clear, hypotf(x - G.pl[i].x, z - G.pl[i].z) - 0.9f);
        }
        if (clear > best) { best = clear; pick = TRY[k]; }
    }
    return pick;
}

static void current_camera(Camera* out) {
    Camera c = G.cam_play;
    if (G.phase == PH_CARD || G.phase == PH_LADDER_END) {
        float a = 0.5f + G.phase_t * 0.1f;
        c.eye = W(sinf(a) * 19, 13.5f, cosf(a) * 19);
        c.target = W(0, 0.5f, 0);
    } else if (G.phase == PH_COUNT) {
        float u = ease_in_out(saturate((G.count_t + 0.5f) / 3.2f));
        // every start corner stays above the score chips for the whole sweep, on 4:3 too
        V3 eye0 = W(-13, 13, 27), tgt0 = W(0, -0.6f, 2.4f);
        c.eye = v3_lerp(eye0, c.eye, u);
        c.target = v3_lerp(tgt0, c.target, u);
    } else if (G.phase == PH_TALLY || G.phase == PH_RESULT) {
        // the tally centers the whole floor; ladder results leave room for the card on the right
        float u = ease_in_out(saturate(G.phase_t / (G.phase == PH_TALLY ? TALLY_RISE : 1.2f)));
        bool narrow = UI_W / UI_H < 1.5f;
        float h = G.phase == PH_TALLY ? 43.0f : narrow ? 49.0f : 36.0f;
        float off = G.phase == PH_TALLY ? 0 : narrow ? 10.9f : 10.5f, oz = G.phase == PH_TALLY ? 1.4f : 0.3f;
        V3 tgt = W(off, 0, oz), eye = W(off, h, oz + h * 0.08f);
        c.eye = v3_lerp(c.eye, eye, u);
        c.target = v3_lerp(c.target, tgt, u);
        c.fovy = lerpf(c.fovy, 40, u);
        // the floor has been seen: come down to the one who took it
        int w = lone_winner();
        float in = w < 0 ? 0 : ease_in_out(saturate((G.phase_t - tally_reveal_time() - HERO_AT) / HERO_IN));
        if (in > 0) {
            const Player* p = &G.pl[w];
            float a = G.hero_a, r = 7.6f;
            c.eye = v3_lerp(c.eye, W(p->x + sinf(a) * r, 3.7f, p->z + cosf(a) * r), in);
            c.target = v3_lerp(c.target, W(p->x, 1.6f, p->z), in);   // room for a jump under the banner
        }
    }
    if (G.shake > 0.001f) {
        float a = G.shake * gfx_sway(), t = G.phase_t;
        V3 o = v3_scale(v3(sinf(t * 41) * a, sinf(t * 37 + 1) * a * 0.6f, cosf(t * 43) * a), ARENA_S);
        c.eye = v3_add(c.eye, o);
        c.target = v3_add(c.target, v3_scale(o, 0.6f));
    }
    *out = c;
}

// ---------------------------------------------------------------- setup

static const float START[MAX_PLAYERS][2] = {{-1, 1}, {1, -1}, {1, 1}, {-1, -1}};

static void reset_players(void) {
    for (int i = 0; i < G.n; i++) {
        Player* p = &G.pl[i];
        memset(p, 0, sizeof *p);
        p->x = START[i][0] * 6.8f;
        p->z = START[i][1] * 6.8f;
        p->yaw = atan2f(-p->x, -p->z);
        // until a pointer has been seen, bombs go a few steps ahead
        p->aim_x = p->x + sinf(p->yaw) * 3;
        p->aim_z = p->z + cosf(p->yaw) * 3;
        p->ink = 1;
        p->loop_sweep = 0.25f * i + 0.5f;
        pose_reset(&p->pose);
    }
    memset(G.bombs, 0, sizeof G.bombs);
    memset(G.pk, 0, sizeof G.pk);
    memset(G.calls, 0, sizeof G.calls);
    memset(G.lead_time, 0, sizeof G.lead_time);
    memset(G.pct, 0, sizeof G.pct);
    G.lead_changes = 0;
    G.lead_now = -1;
    G.lead60 = -1;
    G.leader = -1;
    G.play_frames = 0;
    G.final_t = -1;
    G.final_drop = false;
    G.hitpause = 0;
    G.shake = 0;
    G.revealed = false;
    G.winner_mask = 0;
    G.banner_t = 99;
    G.burst_seen = 0;
    G.burst_hint = 0;
    G.time_left = G.match_time;
    G.prev_time = G.match_time;
    memset(G.prev_cd, 0, sizeof G.prev_cd);
    G.pk_timer = 8.5f * G.pk_rate;
}

static void start_brains(void) {
    for (int i = 0; i < G.n; i++)
        if (!G.setup.human[i] || G.bot[i]) ai_init(i, G.skill[i], G.arch[i], G.setup.seed + i * 101 + G.stage * 7);
}

static void start_stage(void) {
    const Stage* st = &LADDER[G.stage];
    // a stage load is a loading frame: the stage card covers it
    test_exempt_frame();
    G.n = 1 + st->nrivals;
    G.setup.count = G.n;
    for (int k = 0; k < st->nrivals; k++) {
        int i = k + 1;
        G.setup.human[i] = false;
        G.bot[i] = false;
        G.setup.peb[i] = *peb_sample(G.stage * 3 + k + 5);
        G.arch[i] = st->arch[k];
        G.skill[i] = st->skill[k];
    }
    G.match_time = st->time;
    G.pk_rate = st->pickup_rate;
    layout(st->layout);
    grid_init(G.obs, G.nobs);
    reset_players();
    // rivals who "got here first" start with paint down around their corners
    for (int k = 0; k < st->nrivals; k++)
        for (int s = 0; s < st->prepaint; s++) {
            float cx = START[k + 1][0] * 6.0f, cz = START[k + 1][1] * 6.0f;
            float x = cx * rng_range(&G.rng, 0.3f, 1.05f) + rng_range(&G.rng, -2.0f, 2.0f);
            float z = cz * rng_range(&G.rng, 0.3f, 1.05f) + rng_range(&G.rng, -2.0f, 2.0f);
            grid_splat(x, z, rng_range(&G.rng, 1.5f, 2.3f), k + 1, rng_u32(&G.rng), rng_range(&G.rng, 0, TAU_F), true, NULL);
        }
    start_brains();
    G.phase = PH_CARD;
    G.phase_t = 0;
    G.count_t = -0.5f;
    if (test_active())
        test_log("ladder: stage %d '%s' time %.0f target %.0f%% rivals %d tries %d", G.stage + 1, st->name, st->time, st->target, st->nrivals,
                 G.lives);
}

static void init(const MatchSetup* s) {
    // building meshes and textures is a load: it always sits behind a fade or a card
    test_exempt_frame();
    memset(&G, 0, sizeof G);
    memset(s_prof_max, 0, sizeof s_prof_max);
    s_fail_logs = 0;
    G.setup = *s;
    G.n = clampi(s->count, 1, MAX_PLAYERS);
    G.org = world_spot(SPOT_PLAZA);
    g_arena_yaw = world_spot_yaw(SPOT_PLAZA);
    g_arena_c = cosf(g_arena_yaw);
    g_arena_s = sinf(g_arena_yaw);
    world_set_time(TIME_DAY);
    // the plaza's regulars gather round the square to watch
    world_life_focus(G.org, ARENA_HALF * ARENA_S * 1.45f);
    G.rng.s = s->seed * 747796405u + 2891336453u;
    art_init();
    play_camera(&G.cam_play);
    G.cam = G.cam_play;
    for (int k = 0; k < 3; k++) G.water[k] = FOUNTAIN[k];
    music_set_tempo(1.0f);
    audio_ambience(AMB_PLAZA, false);
    int bot_skill = test_active() ? test_get_int("bot_skill", 1) : 1;
    G.bot[0] = s->human[0] && test_active();
    G.skill[0] = bot_skill;
    G.arch[0] = ARCH_COUNT;
    G.dc_at = test_active() ? test_get_int("disconnect_at", -1) : -1;
    G.rc_at = test_active() ? test_get_int("reconnect_at", -1) : -1;
    G.pause_at = test_active() ? test_get_int("pause_at", -1) : -1;

    if (G.n == 1) {
        G.ladder = true;
        G.stage = clampi(test_active() ? test_get_int("stage", 1) - 1 : 0, 0, LADDER_LEN - 1);
        G.stages_left = test_active() ? test_get_int("ladder_len", LADDER_LEN) : LADDER_LEN;
        G.lives = 3;
        G.best_stage = G.stage;
        // autotest: walk the whole ladder, three tries per stage, to prove every stage is reachable
        G.curve = test_active() && test_get_int("ladder_curve", 0);
        if (G.bot[0]) sim_connect(s->pad[0], true);
        start_stage();
        return;
    }

    // a normal match: cpus get distinct personalities, shuffled by seed
    const char* sk = test_active() ? test_get("skills", NULL) : NULL;
    const char* sp = sk;
    int order[ARCH_COUNT] = {ARCH_BRAWLER, ARCH_PAINTER, ARCH_SNIPER, ARCH_LASSO};
    for (int k = ARCH_COUNT - 1; k > 0; k--) {
        int j = (int)((s->seed * 2654435761u >> (k * 3)) % (u32)(k + 1));
        int t = order[k]; order[k] = order[j]; order[j] = t;
    }
    int ncpu = 0;
    for (int i = 0; i < G.n; i++) {
        int skill = clampi(s->cpu_skill, 0, 2);
        if (sp && *sp) {
            skill = clampi(atoi(sp), 0, 2);
            while (*sp && *sp != ',') sp++;
            if (*sp == ',') sp++;
        }
        G.bot[i] = s->human[i] && test_active();
        if (G.bot[i] && !sk) skill = clampi(bot_skill, 0, 2);
        G.skill[i] = skill;
        G.arch[i] = s->human[i] ? ARCH_COUNT : order[ncpu++ % ARCH_COUNT];
        if (G.bot[i]) sim_connect(s->pad[i], true);
    }
    G.match_time = MATCH_TIME;
    G.pk_rate = 1.0f;
    if (test_active() && test_get_int("fuzz", 0)) {
        G.fuzz = true;
        G.fuzz_matches = G.fuzz_left = clampi(test_get_int("fuzz_matches", 4), 1, 50);
        G.match_time = (float)clampi(test_get_int("fuzz_time", 20), 5, 300);
        G.fuzz_rng.s = s->seed * 2654435761u ^ 0xf00du;
    }
    layout(test_active() ? clampi(test_get_int("layout", L_PLAZA), 0, 3) : L_PLAZA);
    grid_init(G.obs, G.nobs);
    reset_players();
    start_brains();
    G.phase = PH_COUNT;
    G.count_t = -0.5f;
    if (test_active()) {
        test_log("paint: %d players, paintable cells %d of %d, obstacles %d", G.n, grid_paintable(), GRID * GRID, G.nobs);
        for (int i = 0; i < G.n; i++)
            test_log("paint: slot %d %s skill %d style %s", i, G.bot[i] ? "bot" : s->human[i] ? "human" : "cpu", G.skill[i],
                     ai_arch_name(G.arch[i]));
    }
}

static void shutdown(void) {
    world_life_focus(v3(0, 0, 0), 0);
    audio_ambience(AMB_NONE, false);
    art_free();
    grid_free();
    music_set_tempo(1.0f);
}

// ---------------------------------------------------------------- scoring

static void refresh_pct(void) {
    float best = 0;
    for (int i = 0; i < G.n; i++) {
        G.pct[i] = grid_pct(i);
        best = maxf(best, G.pct[i]);
    }
    if (best <= 0) { G.leader = -1; return; }
    if (G.leader < 0 || G.pct[G.leader] < best)
        for (int i = 0; i < G.n; i++) if (G.pct[i] >= best) { G.leader = i; break; }
}

// territory in hundredths of a percent, rounded down: what is printed never claims ground not yet won
static int cents(int i) { return grid_count(i) * 10000 / maxi(grid_paintable(), 1); }

// a tenth is enough to print unless it would show two different scores as equal
static bool fine_print(void) {
    for (int i = 0; i < G.n; i++)
        for (int j = i + 1; j < G.n; j++)
            if (cents(i) != cents(j) && cents(i) / 10 == cents(j) / 10) return true;
    return false;
}

static void pct_text(char* out, int n, int c) {
    if (fine_print()) snprintf(out, n, "%d.%02d%%", c / 100, c % 100);
    else snprintf(out, n, "%d.%d%%", c / 100, c / 10 % 10);
}

static int best_rival(void) {
    int best = 0;
    for (int i = 1; i < G.n; i++) best = maxi(best, cents(i));
    return best;
}

static void credit(int i, const PaintResult* r, float x, float z, bool show) {
    if (r->gained <= 0) return;
    Player* p = &G.pl[i];
    p->cells += r->gained;
    p->steals += r->stolen;
    refresh_pct();
    // super charge: stealing pays more, stealing from the leader most, and trailing players charge faster
    float bounty = (G.leader >= 0 && G.leader != i) ? r->from[G.leader] : 0;
    float units = (r->gained - r->stolen) + r->stolen * 1.35f + bounty * 0.25f;
    float behind = G.leader >= 0 ? G.pct[G.leader] - G.pct[i] : 0;
    float catchup = 1 + clampf(behind / 40.0f, 0, 0.1f);
    bool was = p->super >= 1;
    p->super = minf(1, p->super + units / CHARGE_CELLS * catchup);
    if (!was && p->super >= 1) {
        if (is_human(i) && G.burst_seen < 2) { G.burst_seen++; G.burst_hint = 4.5f; }
        fxs(FX_RING, W(p->x, 0.05f, p->z), v3(0, 0, 0), paint_color(i), 1.6f, 0.45f);
        sfx_play(SFX_SPARKLE, 0.5f, 1.2f, pan_of(p->x, p->z));
        rumble(i, 6);
    }
    if (show) {
        float pct = 100.0f * r->gained / grid_paintable();
        call_gain(i, x, z, pct);
        if (r->gained >= 90 && p->stun_t <= 0) face(p, FACE_HAPPY, 0.8f);
        if (r->gained >= 170 && p->voice_t <= 0) {
            sfx_play(SFX_VOICE_YAY, 0.45f, peb_voice(&G.setup.peb[i]), pan_of(x, z));
            p->voice_t = 4.0f;
        }
    }
}

// ---------------------------------------------------------------- actions

static void stun(int v, int by, float t) {
    Player* p = &G.pl[v];
    p->stun_t = t;
    p->immune_t = t + 0.9f;
    p->tint = paint_color(by);
    p->tint_a = 0.92f;
    p->vx = p->vz = 0;
    p->dash_t = 0;
    p->throw_t = 0;
    p->pose.squash = -0.3f;
    p->squash_v = 0;
    p->got_hit++;
    G.pl[by].hits++;
    face(&G.pl[by], FACE_GRIN, 1.0f);
    // holding a charged burst is a gamble: a hit spills some of it
    if (p->super >= 1) p->super = 0.6f;
    G.hitpause = t > 1.2f ? 6 : 4;
    G.shake = maxf(G.shake, t > 1.2f ? 0.3f : 0.16f);
    float pan = pan_of(p->x, p->z);
    sfx_play(SFX_HIT, 0.9f, t > 1.2f ? 0.85f : 1.0f, pan);
    sfx_play(SFX_VOICE_OOF, 0.7f, peb_voice(&G.setup.peb[v]), pan);
    fxb(FX_DROP, W(p->x, PEB_SCALE * 0.9f, p->z), 12, 3.5f, paint_color(by), 0.2f);
    fxb(FX_SPARK, W(p->x, PEB_SCALE * 1.1f, p->z), 6, 3.0f, rgb(255, 250, 230), 0.22f);
    call_event(by, v, p->x, p->z, "Direct hit", 0);
    rumble(v, 16);
    rumble(by, 6);
}

static void land(Bomb* b) {
    b->alive = false;
    int o = b->owner;
    float r = b->mega ? MEGA_R : SPLAT_R;
    PaintResult res = {0};
    float dir = atan2f(b->z1 - b->z0, b->x1 - b->x0);
    grid_splat(b->x1, b->z1, r, o, rng_u32(&G.rng), dir, true, &res);
    credit(o, &res, b->x1, b->z1, true);
    G.pl[o].loop_req = true;
    G.pl[o].loop_x = b->x1;
    G.pl[o].loop_z = b->z1;
    float hit_r = b->mega ? 1.9f : 1.0f;
    for (int j = 0; j < G.n; j++) {
        if (j == o) continue;
        Player* p = &G.pl[j];
        if (p->stun_t > 0 || p->immune_t > 0) continue;
        if (dist2(p->x, p->z, b->x1, b->z1) < hit_r * hit_r) stun(j, o, b->mega ? 1.35f : 1.0f);
    }
    V3 at = W(b->x1, 0.08f, b->z1);
    GXColor c = paint_color(o);
    fxb(FX_DROP, at, b->mega ? 20 : 10, b->mega ? 7.5f : 5.0f, c, b->mega ? 0.34f : 0.24f);
    fxb(FX_PUFF, at, b->mega ? 6 : 3, 1.6f, color_lerp(c, WHITE, 0.5f), b->mega ? 0.9f : 0.5f);
    if (b->mega) fxs(FX_RING, at, v3(0, 0, 0), WHITE, MEGA_R * 1.6f, 0.5f);
    G.shake = maxf(G.shake, b->mega ? 0.32f : 0.07f);
    sfx_play(SFX_SPLAT, b->mega ? 1.0f : 0.75f, b->mega ? 0.72f : rng_range(&G.rng, 0.9f, 1.12f), pan_of(b->x1, b->z1));
    if (b->mega) sfx_play(SFX_SPLASH, 0.7f, 0.9f, pan_of(b->x1, b->z1));
    rumble(o, b->mega ? 8 : 2);
}

static void spawn_bomb(int i) {
    Player* p = &G.pl[i];
    for (int k = 0; k < MAX_BOMBS; k++) {
        Bomb* b = &G.bombs[k];
        if (b->alive) continue;
        b->alive = true;
        b->owner = i;
        b->mega = p->mega > 0;
        if (b->mega) p->mega = 0;
        float fx = sinf(p->yaw), fz = cosf(p->yaw);
        b->x0 = p->x + fx * 0.25f;
        b->z0 = p->z + fz * 0.25f;
        b->x1 = p->throw_x;
        b->z1 = p->throw_z;
        float d = sqrtf(dist2(b->x0, b->z0, b->x1, b->z1));
        b->dur = 0.42f + d * 0.05f + (b->mega ? 0.2f : 0);
        b->h = 0.9f + d * 0.26f + (b->mega ? 1.0f : 0);
        b->t = 0;
        b->spin = rng_range(&G.rng, 0, TAU_F);
        p->bombs++;
        sfx_play(SFX_THROW, 0.7f, b->mega ? 0.8f : rng_range(&G.rng, 0.95f, 1.1f), pan_of(p->x, p->z));
        return;
    }
}

static V3 bomb_pos(const Bomb* b) {
    float u = saturate(b->t / b->dur);
    float x = lerpf(b->x0, b->x1, u), z = lerpf(b->z0, b->z1, u);
    float y = lerpf(PEB_SCALE * 1.05f, 0.2f, u) + 4 * b->h * u * (1 - u);
    return W(x, y, z);
}

static void start_dash(int i) {
    Player* p = &G.pl[i];
    float dx = sinf(p->yaw), dz = cosf(p->yaw);
    if (p->has_target) {
        float tx = p->tx - p->x, tz = p->tz - p->z, l = sqrtf(tx * tx + tz * tz);
        if (l > 0.4f) { dx = tx / l; dz = tz / l; }
    }
    p->dash_dx = dx;
    p->dash_dz = dz;
    p->dash_t = 0.26f;
    p->dash_cd = DASH_CD;
    p->yaw = atan2f(dx, dz);
    p->squash_v = 4.0f;
    sfx_play(SFX_DASH, 0.6f, rng_range(&G.rng, 0.95f, 1.1f), pan_of(p->x, p->z));
    fxb(FX_PUFF, W(p->x, 0.15f, p->z), 5, 1.6f, rgba(255, 255, 255, 200), 0.45f);
    rumble(i, 4);
}

// dash-steal: a dash that connects takes the rival's pickup, or a slice of their burst meter
static void bump(int i, int j) {
    Player *p = &G.pl[i], *o = &G.pl[j];
    o->kx = p->dash_dx * 7.0f;
    o->kz = p->dash_dz * 7.0f;
    o->stagger_t = 0.4f;
    o->throw_t = 0;
    o->pose.squash = -0.25f;
    face(o, FACE_SURPRISED, 0.7f);
    p->dash_t = 0;
    p->vx *= 0.3f;
    p->vz *= 0.3f;
    const char* what = NULL;
    if (o->mega > 0) { o->mega = 0; p->mega = 1; what = "Stole Mega Bomb"; }
    else if (o->roller_t > 0.5f) { p->roller_t = maxf(p->roller_t, o->roller_t); o->roller_t = 0; what = "Stole Roller"; }
    else if (o->sneak_t > 0.5f) { p->sneak_t = maxf(p->sneak_t, o->sneak_t); o->sneak_t = 0; what = "Stole Sneakers"; }
    else if (o->super > 0.15f) {
        float take = minf(o->super, 0.25f);
        o->super -= take;
        p->super = minf(1, p->super + take);
        what = "Stole Charge";
    }
    if (what) {
        p->thefts++;
        call_event(i, j, o->x, o->z, what, 0);
        sfx_play(SFX_COIN, 0.7f, 1.2f, pan_of(o->x, o->z));
        face(p, FACE_GRIN, 0.8f);
    }
    sfx_play(SFX_BUMP, 0.8f, 1.0f, pan_of(o->x, o->z));
    fxb(FX_SPARK, W(o->x, PEB_SCALE * 0.8f, o->z), 6, 2.5f, rgb(255, 250, 230), 0.22f);
    G.shake = maxf(G.shake, 0.12f);
    G.hitpause = 3;
    rumble(i, 6);
    rumble(j, 10);
}

static void burst(int i) {
    Player* p = &G.pl[i];
    p->super = 0;
    p->supers++;
    float r = BURST_R;
    PaintResult res = {0};
    grid_splat(p->x, p->z, r, i, rng_u32(&G.rng), p->yaw, true, &res);
    for (int k = 0; k < 10; k++) {
        float a = k * TAU_F / 10 + rng_range(&G.rng, -0.2f, 0.2f), d = r + rng_range(&G.rng, 0.4f, 1.0f);
        grid_splat(p->x + cosf(a) * d, p->z + sinf(a) * d, rng_range(&G.rng, 0.3f, 0.48f), i, rng_u32(&G.rng), a, true, &res);
    }
    credit(i, &res, p->x, p->z, false);
    p->loop_req = true;
    p->loop_x = p->x;
    p->loop_z = p->z;
    // rivals caught close are stunned, the rest are blown back: timing it is the skill
    for (int j = 0; j < G.n; j++) {
        if (j == i) continue;
        Player* o = &G.pl[j];
        float dx = o->x - p->x, dz = o->z - p->z, d = sqrtf(dx * dx + dz * dz);
        if (d > r + 0.7f) continue;
        if (d < 0.05f) { dx = 1; dz = 0; d = 1; }
        float k = 11.0f * (1 - d / (r + 0.7f)) + 4.5f;
        if (d < BURST_STUN_R && o->immune_t <= 0 && o->stun_t <= 0) stun(j, i, 0.9f);
        o->kx = dx / d * k;
        o->kz = dz / d * k;
        o->stagger_t = maxf(o->stagger_t, 0.6f);
        o->dash_t = 0;
        o->throw_t = 0;
        o->pose.squash = -0.3f;
        if (o->stun_t <= 0) face(o, FACE_SURPRISED, 0.8f);
        rumble(j, 10);
    }
    V3 at = W(p->x, 0.1f, p->z);
    GXColor c = paint_color(i);
    fxs(FX_RING, at, v3(0, 0, 0), WHITE, r + 1.2f, 0.55f);
    fxs(FX_RING, at, v3(0, 0, 0), c, r + 0.4f, 0.7f);
    fxb(FX_DROP, W(p->x, 0.5f, p->z), 24, 8.5f, c, 0.36f);
    fxb(FX_PUFF, at, 8, 3.0f, color_lerp(c, WHITE, 0.6f), 1.0f);
    G.hitpause = 5;
    G.shake = maxf(G.shake, 0.45f);
    G.flash_t = 0.22f;
    G.flash_col = c;
    float pan = pan_of(p->x, p->z);
    sfx_play(SFX_BOOST, 0.9f, 1.0f, pan);
    sfx_play(SFX_SPLAT, 1.0f, 0.6f, pan);
    sfx_play(SFX_SPLASH, 0.8f, 1.0f, pan);
    p->pose.squash = -0.35f;
    p->squash_v = 0;
    face(p, FACE_SHOUT, 1.0f);
    call_event(i, -1, p->x, p->z, "Burst", 100.0f * res.gained / grid_paintable());
    rumble(i, 20);
}

// encircling: run once per frame for one player who might have just closed a loop
static void process_loops(void) {
    for (int k = 0; k < G.n; k++) {
        int i = (G.loop_turn + k) % G.n;
        Player* p = &G.pl[i];
        if (!p->loop_req || p->loop_cd > 0) continue;
        p->loop_req = false;
        p->loop_cd = 0.25f;
        G.loop_turn = i + 1;
        float riv[MAX_PLAYERS * 2];
        int nr = 0;
        for (int j = 0; j < G.n; j++)
            if (j != i) { riv[nr * 2] = G.pl[j].x; riv[nr * 2 + 1] = G.pl[j].z; nr++; }
        PaintResult res = {0};
        float cx = p->loop_x, cz = p->loop_z;
        int got = grid_encircle(i, riv, nr, MAX_POCKET, &res, &cx, &cz);
        if (got <= 0) return;
        if (got >= 60) p->loop_cd = 2.5f;
        credit(i, &res, cx, cz, false);
        p->pockets++;
        p->pocket_cells += got;
        if (got >= 40) {
            call_event(i, -1, cx, cz, "Loop", 100.0f * got / grid_paintable());
            world_life_react(LIFE_CHEER);
            fxs(FX_RING, W(cx, 0.05f, cz), v3(0, 0, 0), paint_color(i), sqrtf(got) * CELL * 0.9f + 0.8f, 0.5f);
            fxb(FX_DROP, W(cx, 0.1f, cz), 10, 3.0f, paint_color(i), 0.2f);
            sfx_play(SFX_COMBO, 0.7f, 1.0f, pan_of(cx, cz));
            face(p, FACE_GRIN, 0.9f);
            rumble(i, 8);
        }
        return;
    }
}

// ---------------------------------------------------------------- pickups

static const char* PK_NAME[PK_COUNT] = {"Roller", "Mega Bomb", "Sneakers"};

static void spawn_pickup(int kind, bool neutral) {
    int slot = -1;
    for (int k = 0; k < MAX_PICKUPS; k++) if (!G.pk[k].alive) { slot = k; break; }
    if (slot < 0) return;
    // candidate spots away from everyone; normally nudged toward whoever trails the leader
    int last = -1;
    for (int i = 0; i < G.n; i++) if (last < 0 || G.pct[i] < G.pct[last]) last = i;
    float best = -1e9f, bx = 0, bz = 0;
    for (int c = 0; c < 14; c++) {
        float x = rng_range(&G.rng, -8, 8), z = rng_range(&G.rng, -8, 8);
        if (arena_sdf(x, z) > -1.2f || obstacles_sdf(x, z) < 1.0f) continue;
        float dmin = 1e9f;
        for (int i = 0; i < G.n; i++) dmin = minf(dmin, sqrtf(dist2(x, z, G.pl[i].x, G.pl[i].z)));
        if (dmin < 2.5f) continue;
        float sc;
        if (neutral || G.n == 1 || G.leader < 0) sc = dmin;
        else sc = sqrtf(dist2(x, z, G.pl[G.leader].x, G.pl[G.leader].z)) - sqrtf(dist2(x, z, G.pl[last].x, G.pl[last].z)) * 0.1f;
        sc += rng_range(&G.rng, 0, 1.5f);
        if (sc > best) { best = sc; bx = x; bz = z; }
    }
    if (best <= -1e8f) return;
    Pickup* p = &G.pk[slot];
    p->alive = true;
    p->kind = kind;
    p->x = bx;
    p->z = bz;
    p->t = 0;
    p->life = 15;
    sfx_play(SFX_SPARKLE, 0.5f, 1.0f, pan_of(bx, bz));
}

static void step_pickups(void) {
    G.pk_timer -= DT;
    if (G.pk_timer <= 0) {
        float r = rng_f(&G.rng);
        int kind = r < 0.36f ? PK_ROLLER : r < 0.64f ? PK_MEGA : PK_SNEAKERS;
        if (G.pk_rate < 0.5f && G.ladder && LADDER[G.stage].nrivals > 0) kind = rng_f(&G.rng) < 0.6f ? PK_MEGA : kind;
        spawn_pickup(kind, false);
        G.pk_timer = rng_range(&G.rng, 8.5f, 11.5f) * G.pk_rate;
    }
    for (int k = 0; k < MAX_PICKUPS; k++) {
        Pickup* pk = &G.pk[k];
        if (!pk->alive) continue;
        float prev = pk->t;
        pk->t += DT;
        if (prev < 0.42f && pk->t >= 0.42f) {
            fxs(FX_RING, W(pk->x, 0.05f, pk->z), v3(0, 0, 0), WHITE, 1.6f, 0.45f);
            sfx_play(SFX_LAND, 0.5f, 1.2f, pan_of(pk->x, pk->z));
        }
        if (pk->t > pk->life) {
            pk->alive = false;
            fxb(FX_PUFF, W(pk->x, 0.5f, pk->z), 5, 1.5f, WHITE, 0.6f);
            continue;
        }
        if (pk->t < 0.42f || G.phase != PH_PLAY) continue;
        int i = -1;
        float near = 0.95f * 0.95f;
        for (int j = 0; j < G.n; j++) {
            float d = dist2(G.pl[j].x, G.pl[j].z, pk->x, pk->z);
            if (G.pl[j].stun_t <= 0 && d <= near) { near = d; i = j; }
        }
        if (i >= 0) {
            Player* p = &G.pl[i];
            pk->alive = false;
            p->pickups++;
            if (pk->kind == PK_ROLLER) p->roller_t = PICKUP_TIME;
            else if (pk->kind == PK_MEGA) p->mega = 1;
            else p->sneak_t = PICKUP_TIME;
            fxb(FX_SPARK, W(pk->x, 0.7f, pk->z), 10, 4.0f, rgb(255, 246, 210), 0.3f);
            float pan = pan_of(pk->x, pk->z);
            sfx_play(SFX_COIN, 0.8f, 1.0f, pan);
            call_event(i, -1, pk->x, pk->z, PK_NAME[pk->kind], 0);
            face(p, FACE_GRIN, 0.9f);
            p->pose.squash = 0.2f;
            rumble(i, 8);
        }
    }
}

// ---------------------------------------------------------------- players

static void read_pointer(int i, float px, float py, bool valid) {
    Player* p = &G.pl[i];
    p->ptr_x = px;
    p->ptr_y = py;
    p->ptr_ok = valid;
    V3 hit;
    if (!valid || !gfx_pick_plane(px, py, G.org.y, &hit)) { p->has_target = false; return; }
    float x, z;
    world_to_arena(G.org, hit, &x, &z);
    float tx = x, tz = z;
    clamp_in_arena(&tx, &tz, PEB_R);
    p->tx = tx;
    p->tz = tz;
    p->has_target = true;
    float ax = x, az = z;
    sdf_push(&ax, &az, NULL, NULL, 0.3f);
    float dx = ax - p->x, dz = az - p->z, l = sqrtf(dx * dx + dz * dz);
    if (l > BOMB_RANGE) { ax = p->x + dx / l * BOMB_RANGE; az = p->z + dz / l * BOMB_RANGE; }
    p->aim_x = ax;
    p->aim_z = az;
}

static void step_player(int i, bool act, bool rb, bool rd, bool rs) {
    Player* p = &G.pl[i];
    p->bomb_cd = maxf(0, p->bomb_cd - DT);
    p->dash_cd = maxf(0, p->dash_cd - DT);
    p->immune_t = maxf(0, p->immune_t - DT);
    p->face_t = maxf(0, p->face_t - DT);
    p->roller_t = maxf(0, p->roller_t - DT);
    p->sneak_t = maxf(0, p->sneak_t - DT);
    p->stagger_t = maxf(0, p->stagger_t - DT);
    p->empty_t = maxf(0, p->empty_t - DT);
    p->throw_anim = maxf(0, p->throw_anim - DT);
    p->voice_t = maxf(0, p->voice_t - DT);
    p->loop_cd = maxf(0, p->loop_cd - DT);
    if (p->loop_delay > 0 && (p->loop_delay -= DT) <= 0) { p->loop_req = true; p->loop_x = p->x; p->loop_z = p->z; }
    // a slow sweep catches pockets closed any other way (bombs, rivals painting around us)
    if ((p->loop_sweep -= DT) <= 0) { p->loop_sweep = 1.0f; p->loop_req = true; p->loop_x = p->x; p->loop_z = p->z; }
    if (p->stun_t > 0) p->stun_t = maxf(0, p->stun_t - DT);
    else p->tint_a = approach(p->tint_a, 0, 1.8f);
    if (act) p->ink = minf(1, p->ink + INK_REFILL * DT);
    p->super_full_t = p->super >= 1 ? p->super_full_t + DT : 0;
    bool free = act && p->stun_t <= 0 && p->stagger_t <= 0;

    // a press just before the arm is ready again still throws
    p->bomb_buf = rb ? 0.15f : maxf(0, p->bomb_buf - DT);
    if (free) {
        if (p->bomb_buf > 0) {
            if (p->bomb_cd <= 0 && p->throw_t <= 0 && p->ink >= BOMB_COST) {
                p->ink -= BOMB_COST;
                p->bomb_buf = 0;
                p->throw_t = 0.12f;
                p->throw_x = p->aim_x;
                p->throw_z = p->aim_z;
            } else if (rb && p->ink < BOMB_COST && p->empty_t <= 0) {
                p->empty_t = 0.45f;
                if (is_human(i)) sfx_play(SFX_UI_ERROR, 0.35f, 1.2f, 0);
            }
        }
        if (rd && p->dash_cd <= 0 && p->dash_t <= 0) start_dash(i);
        if (rs && p->super >= 1) burst(i);
    }
    if (p->throw_t > 0) {
        p->throw_t -= DT;
        p->yaw = approach_angle(p->yaw, atan2f(p->throw_x - p->x, p->throw_z - p->z), 20);
        if (p->throw_t <= 0) {
            p->throw_t = 0;
            spawn_bomb(i);
            p->throw_anim = 0.3f;
            p->pose.charge = -1;
            p->bomb_cd = 0.3f;
            p->squash_v += 2.0f;
        }
    }

    int under = grid_owner_at(p->x, p->z);
    float maxs = RUN_SPEED * (p->sneak_t > 0 ? 1.45f : 1.0f) * (under == i ? 1.1f : 1.0f) * (p->throw_t > 0 ? 0.6f : 1.0f);
    float dvx = 0, dvz = 0;
    if (free && p->has_target && p->dash_t <= 0) {
        float dx = p->tx - p->x, dz = p->tz - p->z, d = sqrtf(dx * dx + dz * dz);
        if (d > 0.18f) {
            float s = minf(maxs, d * 4.2f);
            dvx = dx / d * s;
            dvz = dz / d * s;
        }
    }
    if (p->dash_t > 0) {
        p->dash_t = maxf(0, p->dash_t - DT);
        float k = 0.45f + 0.55f * saturate(p->dash_t / 0.26f), ds = 13.0f * (p->sneak_t > 0 ? 1.15f : 1.0f);
        p->vx = p->dash_dx * ds * k;
        p->vz = p->dash_dz * ds * k;
        for (int j = 0; j < G.n; j++) {
            Player* o = &G.pl[j];
            if (j == i || o->stun_t > 0 || o->stagger_t > 0) continue;
            if (dist2(o->x, o->z, p->x, p->z) > 0.9f * 0.9f) continue;
            bump(i, j);
            break;
        }
    } else {
        float rate = free ? 11.0f : 5.0f;
        p->vx = approach(p->vx, dvx, rate);
        p->vz = approach(p->vz, dvz, rate);
    }
    p->kx = approach(p->kx, 0, 4.5f);
    p->kz = approach(p->kz, 0, 4.5f);
    float ox = p->x, oz = p->z;
    p->x += (p->vx + p->kx) * DT;
    p->z += (p->vz + p->kz) * DT;
    sdf_push(&p->x, &p->z, &p->vx, &p->vz, PEB_R);
    float mx = p->x - ox, mz = p->z - oz;
    p->speed = sqrtf(mx * mx + mz * mz) / DT;
    if (p->throw_t <= 0 && p->speed > 0.4f && p->stun_t <= 0) p->yaw = approach_angle(p->yaw, atan2f(mx, mz), 14);

    // paint trail under the feet (the roller paints a wide band in front)
    if (act && p->stun_t <= 0 && p->speed > 0.3f) {
        float r = p->dash_t > 0 ? DASH_R : p->roller_t > 0 ? ROLLER_R : p->sneak_t > 0 ? TRAIL_R * 1.25f : TRAIL_R;
        float fx = 0, fz = 0;
        if (p->roller_t > 0 && p->dash_t <= 0) { fx = sinf(p->yaw) * 0.72f; fz = cosf(p->yaw) * 0.72f; }
        PaintResult res = {0};
        grid_capsule(ox + fx, oz + fz, p->x + fx, p->z + fz, r, i, &res);
        credit(i, &res, p->x, p->z, false);
        // about to run back onto our own (older) paint: that may close a loop. probe ahead of the
        // fresh trail, and check again a moment later once the trail has actually joined up
        float sp = maxf(p->speed, 0.01f), ahead = r + 0.2f;
        int probe = grid_owner_at(p->x + mx / (sp * DT) * ahead, p->z + mz / (sp * DT) * ahead);
        bool outside = probe != i;
        if (p->outside && !outside) p->loop_delay = 0.12f;
        p->outside = outside;
        // footsteps on the paving, for the people holding remotes only
        if (is_human(i) && p->dash_t <= 0 && (p->step_t -= DT) <= 0) {
            p->step_t = 0.27f;
            sfx_footstep(SURF_STONE, saturate(p->speed / RUN_SPEED), pan_of(p->x, p->z));
        }
        p->fleck_t -= DT;
        if (p->fleck_t <= 0) {
            p->fleck_t = p->roller_t > 0 ? 0.09f : 0.2f;
            fxs(FX_DROP, W(p->x + fx, 0.12f, p->z + fz),
                     v3(rng_range(&G.rng, -0.8f, 0.8f), rng_range(&G.rng, 1.2f, 2.2f), rng_range(&G.rng, -0.8f, 0.8f)), paint_color(i),
                     0.1f, 0.4f);
        }
        if (p->sneak_t > 0 && ((G.play_frames + i) % 6) == 0)
            fxs(FX_PUFF, W(p->x, 0.15f, p->z), v3(0, 0.3f, 0), rgba(255, 255, 255, 160), 0.35f, 0.5f);
    }
}

static void separate_players(void) {
    for (int i = 0; i < G.n; i++)
        for (int j = i + 1; j < G.n; j++) {
            Player *a = &G.pl[i], *b = &G.pl[j];
            float dx = b->x - a->x, dz = b->z - a->z, d2 = dx * dx + dz * dz, m = PEB_R * 1.8f;
            if (d2 >= m * m) continue;
            float d = sqrtf(d2);
            if (d < 1e-4f) { dx = 1; dz = 0; d = 1; }
            float push = (m - d) * 0.5f;
            a->x -= dx / d * push; a->z -= dz / d * push;
            b->x += dx / d * push; b->z += dz / d * push;
            sdf_push(&a->x, &a->z, &a->vx, &a->vz, PEB_R);
            sdf_push(&b->x, &b->z, &b->vx, &b->vz, PEB_R);
        }
}

static void update_pose(int i) {
    Player* p = &G.pl[i];
    PebPose* ps = &p->pose;
    PebAnim anim = PEB_IDLE;
    PebFace fc = FACE_AUTO;
    bool winner = (G.winner_mask >> i) & 1;
    bool end = (G.phase == PH_TALLY && G.revealed) || G.phase == PH_RESULT || G.phase == PH_LADDER_END;
    if (end) {
        int place = 1;
        for (int j = 0; j < G.n; j++) if (G.pct[j] > G.pct[i]) place++;
        bool won = G.ladder ? (i == 0 ? G.stage_won : !G.stage_won) : winner;
        anim = won ? PEB_CELEBRATE : place == G.n && G.n > 2 ? PEB_SAD : PEB_IDLE;
        fc = won ? FACE_HAPPY : place == G.n && G.n > 1 ? FACE_SAD : FACE_AUTO;
    } else if (p->stun_t > 0) {
        anim = PEB_DIZZY;
        fc = FACE_DIZZY;
    } else if (p->stagger_t > 0) {
        anim = PEB_DIZZY;
        fc = FACE_SURPRISED;
    } else if (p->throw_t > 0 || p->throw_anim > 0) {
        anim = PEB_THROW;
        fc = FACE_DETERMINED;
    } else if (p->speed > 0.6f) {
        anim = PEB_RUN;
        fc = FACE_DETERMINED;
    } else if (G.phase == PH_COUNT && G.count_t > 2.2f) {
        fc = FACE_DETERMINED;
    }
    if (p->face_t > 0 && p->stun_t <= 0 && !end) fc = p->face;
    // a quick flinch when a rival bomb is about to land on us
    if (G.phase == PH_PLAY && p->stun_t <= 0 && p->face_t <= 0)
        for (int k = 0; k < MAX_BOMBS; k++) {
            const Bomb* b = &G.bombs[k];
            if (b->alive && b->owner != i && b->dur - b->t < 0.35f && dist2(b->x1, b->z1, p->x, p->z) < 1.6f * 1.6f) fc = FACE_SURPRISED;
        }
    if (anim != ps->anim) { ps->anim = anim; ps->t = 0; }
    ps->t += DT;
    ps->speed = p->speed / PEB_SCALE;
    ps->face = fc;
    if (p->throw_t > 0) ps->charge = 1 - p->throw_t / 0.12f;
    else ps->charge = approach(ps->charge, 0, 7);
    ps->lean = p->dash_t > 0 ? 0.32f : 0.12f * saturate(p->speed / RUN_SPEED);
    float acc = -170 * ps->squash - 13 * p->squash_v;
    p->squash_v += acc * DT;
    ps->squash = clampf(ps->squash + p->squash_v * DT, -0.4f, 0.4f);
    ps->paint = with_alpha(p->tint, p->tint_a);
    float fy = sinf(p->yaw), fz = cosf(p->yaw);
    if (p->has_target) {
        float dx = p->tx - p->x, dz = p->tz - p->z, l = sqrtf(dx * dx + dz * dz) + 1e-4f;
        ps->look_x = clampf((dx * fz - dz * fy) / l, -1, 1) * 0.6f;
    }
    ps->look_y = end ? 0.5f : -0.1f;
    // both hands on the roller's pole, or round a mega bomb; the throwing arm lets go
    bool roll = p->roller_t > 0 && G.phase == PH_PLAY, carry = p->mega > 0 && !roll, busy = p->stun_t > 0 || p->throw_t > 0 || p->throw_anim > 0;
    if (roll || carry) {
        float hip = peb_hip_height(&G.setup.peb[i]), k = 1 / PEB_SCALE;
        if (roll) {
            ps->hand_at[0] = v3(-0.03f, 0.95f * k - hip, (0.27f - p->roll_in) * k);
            ps->hand_at[1] = v3(0.03f, 0.76f * k - hip, (0.42f - p->roll_in) * k);
        } else {
            ps->hand_at[0] = v3(-0.34f * k, 1.1f * k - hip, 0.56f * k);
            ps->hand_at[1] = v3(0.34f * k, 1.1f * k - hip, 0.56f * k);
        }
    }
    ps->hand_w[0] = approach(ps->hand_w[0], (roll || carry) && !busy ? 1 : 0, 14);
    ps->hand_w[1] = approach(ps->hand_w[1], (roll || carry) && p->stun_t <= 0 ? 1 : 0, 14);
    // near a wall the roller is drawn in rather than pushed through it
    float in = 0;
    if (roll)
        for (int e = -1; e <= 1; e++) {
            float sx = p->x + fy * 0.78f + fz * 0.7f * e, sz = p->z + fz * 0.78f - fy * 0.7f * e;
            in = maxf(in, 0.2f - minf(-arena_sdf(sx, sz), obstacles_sdf(sx, sz)));
        }
    p->roll_in = approach(p->roll_in, minf(in, 0.46f), 18);
}

// ---------------------------------------------------------------- flow

// autotest fuzz: pointer jumps (some off screen), button mashing and shakes on top of the brains
static void fuzz_pad(int i, VPad* vp) {
    Rng* r = &G.fuzz_rng;
    if (G.fz_t[i] > 0) {
        G.fz_t[i] -= DT;
        vp->px = G.fz_x[i]; vp->py = G.fz_y[i]; vp->valid = G.fz_valid[i];
    } else if (rng_f(r) < 0.03f) {
        G.fz_t[i] = rng_range(r, 0.05f, 0.6f);
        G.fz_x[i] = rng_range(r, -80, UI_W + 80);
        G.fz_y[i] = rng_range(r, -80, UI_H + 80);
        G.fz_valid[i] = rng_f(r) < 0.85f;
    }
    if (rng_f(r) < 0.12f) {
        static const u32 btn[4] = {BTN_A, BTN_B, BTN_1, BTN_A | BTN_B};
        G.fz_held[i] = rng_f(r) < 0.5f ? 0 : btn[rng_int(r, 4)];
    }
    vp->held |= G.fz_held[i];
    if (rng_f(r) < 0.02f) vp->shake = true;
}

static void gather_and_step(bool act) {
    u64 t0;
    bool rb[MAX_PLAYERS] = {0}, rd[MAX_PLAYERS] = {0}, rs[MAX_PLAYERS] = {0};
    for (int i = 0; i < G.n; i++) {
        Player* p = &G.pl[i];
        VPad vp = {0};
        // a dropped remote hands its slot to a cpu until it reconnects
        bool dropped = G.setup.human[i] && !g_pad[G.setup.pad[i]].connected;
        if (dropped != G.dc[i]) {
            G.dc[i] = dropped;
            if (dropped && !G.bot[i]) ai_init(i, 1, ARCH_PAINTER, G.setup.seed + i * 17);
            call_event(i, i, p->x, p->z, dropped ? "CPU is covering" : "Back in control", 0);
            if (test_active()) test_log("paint: slot %d remote %s at play frame %d", i, dropped ? "disconnected" : "reconnected", G.play_frames);
        }
        if (dropped && act) G.auto_t[i] += DT;
        t0 = prof_now();
        if (!G.setup.human[i] || G.bot[i] || G.dc[i]) ai_update(i, &vp);
        prof_add(PF_AI, t0);
        if (G.fuzz) fuzz_pad(i, &vp);
        float px, py;
        bool valid, shake;
        u32 held, down;
        if (G.setup.human[i] && !G.dc[i]) {
            if (G.bot[i]) {
                int ch = G.setup.pad[i];
                if (G.pause_state == 1 && p->throw_t > 0) {
                    vp.held |= BTN_PLUS;
                    G.pause_state = 2;
                    G.pause_bombs = p->bombs;
                    test_log("pause: pressing + during a throw windup (throw_t %.3f) at play frame %d", p->throw_t, G.play_frames);
                }
                sim_point(ch, vp.px, vp.py);
                sim_hold(ch, vp.held);
                if (vp.shake) sim_shake(ch);
            }
            const Pad* pd = &g_pad[G.setup.pad[i]];
            px = pd->px; py = pd->py; valid = pd->ptr_valid;
            held = pd->held; down = pd->down | p->late_down; shake = pd->shake || p->late_shake;
        } else {
            px = vp.px; py = vp.py; valid = vp.valid;
            held = vp.held; down = held & ~p->held_prev; shake = vp.shake;
        }
        p->held_prev = held;
        p->late_down = 0;
        p->late_shake = false;
        p->press = approach(p->press, (held & (BTN_A | BTN_B)) ? 1.0f : 0.0f, 25);
        read_pointer(i, px, py, valid);
        rb[i] = down & BTN_A;
        rd[i] = down & BTN_B;
        rs[i] = shake || (down & (BTN_DPAD | BTN_1));
    }
    t0 = prof_now();
    for (int i = 0; i < G.n; i++) step_player(i, act, rb[i], rd[i], rs[i]);
    separate_players();
    prof_add(PF_STEP, t0);
}

// the picture freezes for a few frames on a hit, but thumbs do not: presses made then count on the next step
static void catch_presses(void) {
    for (int i = 0; i < G.n; i++) {
        if (!is_human(i)) continue;
        const Pad* pd = &g_pad[G.setup.pad[i]];
        G.pl[i].late_down |= pd->down;
        G.pl[i].late_shake |= pd->shake;
    }
}

static void step_bombs(void) {
    u64 t0 = prof_now();
    for (int k = 0; k < MAX_BOMBS; k++) {
        Bomb* b = &G.bombs[k];
        if (!b->alive) continue;
        b->t += DT;
        b->spin += DT * 9;
        if ((G.play_frames + k) % 6 == 0) fxs(FX_DROP, bomb_pos(b), v3(0, -0.5f, 0), paint_color(b->owner), b->mega ? 0.15f : 0.09f, 0.3f);
        if (b->t >= b->dur) land(b);
    }
    prof_add(PF_BOMBS, t0);
}

static void fun_metrics(void) {
    G.lead_sample_t += DT;
    if (G.lead_sample_t < 0.25f) return;
    G.lead_sample_t = 0;
    int best = -1;
    for (int i = 0; i < G.n; i++) if (best < 0 || G.pct[i] > G.pct[best]) best = i;
    if (best < 0 || G.pct[best] <= 0) return;
    if (G.lead_now < 0) G.lead_now = best;
    else if (best != G.lead_now && G.pct[best] > G.pct[G.lead_now] + 0.25f) { G.lead_now = best; G.lead_changes++; }
    G.lead_time[G.lead_now] += 0.25f;
    if (G.lead60 < 0 && G.play_frames >= 60 * 60) G.lead60 = G.lead_now;
}

static void log_match(void) {
    if (!test_active()) return;
    int order[MAX_PLAYERS];
    for (int i = 0; i < G.n; i++) order[i] = i;
    for (int a = 0; a < G.n; a++)
        for (int b = a + 1; b < G.n; b++)
            if (G.pct[order[b]] > G.pct[order[a]]) { int t = order[a]; order[a] = order[b]; order[b] = t; }
    float sum = 0;
    for (int i = 0; i < G.n; i++) {
        Player* p = &G.pl[i];
        sum += G.pct[i];
        test_log("paint: slot %d %s skill %d style %s pct %.1f bombs %d hits %d got_hit %d supers %d pickups %d thefts %d loops %d(%d cells) steals %d",
                 i, G.bot[i] ? "bot" : G.setup.human[i] ? "human" : "cpu", G.skill[i], ai_arch_name(G.arch[i]), G.pct[i], p->bombs, p->hits,
                 p->got_hit, p->supers, p->pickups, p->thefts, p->pockets, p->pocket_cells, p->steals);
        test_log("skillres slot=%d kind=%s skill=%d style=%s pct=%.1f", i, G.bot[i] ? "bot" : "cpu", G.skill[i], ai_arch_name(G.arch[i]), G.pct[i]);
    }
    char pl[200];
    int o = snprintf(pl, sizeof pl, "perf max ms:");
    for (int k = 0; k < PF_COUNT; k++) o += snprintf(pl + o, sizeof pl - o, " %s %.2f", PF_NAME[k], s_prof_max[k]);
    test_log("%s", pl);
    if (G.n > 1) {
        float margin = G.pct[order[0]] - G.pct[order[1]];
        test_log("fun: lead_changes=%d margin=%.1f winner_led=%.0f%% winner=%d players=%d lead60=%d lead60_won=%d", G.lead_changes, margin,
                 100.0f * G.lead_time[order[0]] / maxf(G.match_time, 1), order[0], G.n, G.lead60, G.lead60 == order[0]);
    }
    test_expect(sum <= 100.01f, "territory sums to %.2f%%", sum);
    if (G.pause_at >= 0) test_expect(G.pause_state == 5, "pause probe did not complete (state %d)", G.pause_state);
    test_expect(G.play_frames == (int)(G.match_time * 60 + 0.5f), "match played %d frames, expected %d", G.play_frames, (int)(G.match_time * 60 + 0.5f));
}

// cooldown limits for the bounds checks: bomb, dash, immunity
static const float CD_MAX[3] = {0.3f, DASH_CD, 1.35f + 0.9f};

static void check_state(void) {
    EXPECT(G.phase >= PH_CARD && G.phase <= PH_LADDER_END, "bad phase %d", G.phase);
    EXPECT(G.leader >= -1 && G.leader < G.n, "bad leader %d", G.leader);
    EXPECT(finite_f(G.time_left) && G.time_left >= 0 && G.time_left <= G.match_time + 1e-3f, "bad clock %.3f", G.time_left);
    if (G.phase == PH_PLAY) EXPECT(G.time_left <= G.prev_time + 1e-4f, "clock went backwards %.4f -> %.4f", G.prev_time, G.time_left);
    G.prev_time = G.phase == PH_PLAY ? G.time_left : G.match_time;
    float sum = 0;
    for (int i = 0; i < G.n; i++) {
        Player* p = &G.pl[i];
        float f[] = {p->x, p->z, p->vx, p->vz, p->kx, p->kz, p->yaw, p->speed, p->ink, p->super, p->stun_t, p->tint_a, p->pose.squash};
        for (int k = 0; k < ARRAY_LEN(f); k++) EXPECT(finite_f(f[k]), "slot %d field %d not finite", i, k);
        EXPECT(arena_sdf(p->x, p->z) <= -PEB_R + 0.03f, "slot %d left the arena at (%.2f, %.2f)", i, p->x, p->z);
        EXPECT(obstacles_sdf(p->x, p->z) >= PEB_R - 0.05f, "slot %d inside a prop at (%.2f, %.2f)", i, p->x, p->z);
        EXPECT(p->ink >= 0 && p->ink <= 1 && p->super >= 0 && p->super <= 1, "slot %d ink %.3f super %.3f out of range", i, p->ink, p->super);
        EXPECT(p->stun_t >= 0 && p->stun_t <= 1.36f && p->stagger_t >= 0 && p->stagger_t <= 0.61f && p->dash_t >= 0 && p->dash_t <= 0.27f &&
               p->throw_t >= 0 && p->throw_t <= 0.13f && p->roller_t >= 0 && p->roller_t <= PICKUP_TIME && p->sneak_t >= 0 &&
               p->sneak_t <= PICKUP_TIME && (p->mega == 0 || p->mega == 1), "slot %d timers out of range", i);
        float cd[3] = {p->bomb_cd, p->dash_cd, p->immune_t};
        for (int k = 0; k < 3; k++) {
            EXPECT(cd[k] >= 0 && cd[k] <= CD_MAX[k] + 1e-4f, "slot %d cooldown %d = %.3f out of range", i, k, cd[k]);
            // cooldowns only ever tick down by one step, or get re-armed by an action
            EXPECT(cd[k] >= G.prev_cd[i][k] - DT - 1e-4f || G.phase != PH_PLAY || !G.fuzz, "slot %d cooldown %d dropped %.3f -> %.3f", i, k, G.prev_cd[i][k], cd[k]);
            G.prev_cd[i][k] = cd[k];
        }
        EXPECT(G.pct[i] >= 0 && G.pct[i] <= 100, "slot %d territory %.2f%%", i, G.pct[i]);
        sum += G.pct[i];
    }
    EXPECT(sum <= 100.01f, "territory sums to %.2f%%", sum);
    for (int k = 0; k < MAX_BOMBS; k++) {
        const Bomb* b = &G.bombs[k];
        if (!b->alive) continue;
        EXPECT(b->owner >= 0 && b->owner < G.n && finite_f(b->x1) && finite_f(b->z1) && arena_sdf(b->x1, b->z1) <= 0.05f && b->t >= 0 &&
               b->t <= b->dur + DT, "bomb %d invalid (owner %d at %.2f, %.2f)", k, b->owner, b->x1, b->z1);
    }
    for (int k = 0; k < MAX_PICKUPS; k++) {
        const Pickup* pk = &G.pk[k];
        if (!pk->alive) continue;
        EXPECT(pk->kind >= 0 && pk->kind < PK_COUNT && arena_sdf(pk->x, pk->z) <= 0 && pk->t >= 0, "pickup %d invalid", k);
    }
}

static void check_invariants(void) {
    if (!test_active()) return;
    if (G.fuzz) {
        G.fuzz_steps++;
        check_state();
        if ((G.fuzz_steps % 30) == 0) EXPECT(grid_selfcheck(), "grid tallies drifted from the cells");
        return;
    }
    if ((G.play_frames % 15) != 0) return;
    check_state();
    if ((G.play_frames % 300) == 0) EXPECT(grid_selfcheck(), "grid tallies drifted from the cells");
    float sum = 0;
    for (int i = 0; i < G.n; i++) {
        Player* p = &G.pl[i];
        EXPECT(finite_f(p->x) && finite_f(p->z) && finite_f(p->vx) && finite_f(p->vz) && finite_f(p->super) && finite_f(p->ink) && finite_f(p->yaw),
               "slot %d has non-finite state", i);
        EXPECT(arena_sdf(p->x, p->z) <= -PEB_R + 0.03f, "slot %d left the arena at (%.2f, %.2f)", i, p->x, p->z);
        EXPECT(obstacles_sdf(p->x, p->z) >= PEB_R - 0.05f, "slot %d overlaps an obstacle at (%.2f, %.2f) sdf %.2f", i, p->x, p->z,
               obstacles_sdf(p->x, p->z));
        sum += G.pct[i];
    }
    EXPECT(sum <= 100.01f, "territory sums to %.2f%%", sum);
    if ((G.play_frames % (15 * 60)) == 0 && G.play_frames > 0) {
        char line[160];
        int o = snprintf(line, sizeof line, "paint t=%2.0fs:", G.play_frames / 60.0f);
        for (int i = 0; i < G.n && o < (int)sizeof line; i++) o += snprintf(line + o, sizeof line - o, " %.1f", G.pct[i]);
        test_log("%s  texels=%d tris=%u", line, grid_texels_last(), (unsigned)gfx_tris_last_frame());
    }
}

// a human pressed A to skip the outro
static bool skip_pressed(void) {
    for (int i = 0; i < G.n; i++)
        if (is_human(i) && !G.bot[i] && (g_pad[G.setup.pad[i]].down & BTN_A)) return true;
    return false;
}

static void next_fuzz_match(void) {
    log_match();
    test_log("fuzz: match %d of %d done, %d steps so far", G.fuzz_matches - G.fuzz_left + 1, G.fuzz_matches, G.fuzz_steps);
    G.fuzz_left--;
    test_exempt_frame();
    fx_clear();
    layout((G.layout + 1) % 4);
    grid_init(G.obs, G.nobs);
    reset_players();
    start_brains();
    G.phase = PH_COUNT;
    G.phase_t = 0;
    G.count_t = 2.0f;
}

static void end_of_play(void) {
    if (G.fuzz && G.fuzz_left > 1) { next_fuzz_match(); return; }
    if (G.fuzz) test_log("fuzz: %d steps over %d matches", G.fuzz_steps, G.fuzz_matches);
    int best = 0;
    for (int i = 0; i < G.n; i++) best = maxi(best, grid_count(i));
    G.winner_mask = 0;
    for (int i = 0; i < G.n; i++) if (grid_count(i) == best) G.winner_mask |= 1 << i;
    G.tick_last = -1;
    log_match();
    G.phase_t = 0;
    if (G.ladder) {
        const Stage* st = &LADDER[G.stage];
        G.stage_won = cents(0) >= (int)(st->target * 100) && (!st->must_win || cents(0) > best_rival());
        // counted now, so leaving while the card is up keeps it
        if (G.stage_won && !G.curve) { G.cleared++; G.best_stage = G.stage + 1; }
        G.phase = PH_RESULT;
        sfx_play(G.stage_won ? SFX_FANFARE : SFX_AWW, 0.8f, 1.0f, 0);
        if (G.stage_won) fxb(FX_CONFETTI, W(G.pl[0].x, PEB_SCALE * 1.6f, G.pl[0].z), 50, 6.0f, WHITE, 0.28f);
        if (test_active())
            test_log("ladder: stage %d '%s' %s pct %.2f target %.0f best_rival %.2f", G.stage + 1, st->name, G.stage_won ? "CLEARED" : "missed",
                     cents(0) / 100.0f, st->target, best_rival() / 100.0f);
    } else {
        G.phase = PH_TALLY;
    }
}

static bool update(void) {
    G.flash_t = maxf(0, G.flash_t - DT);
    if (G.hitpause > 0) { G.hitpause--; catch_presses(); grid_upload(); return false; }
    G.phase_t += DT;
    G.banner_t += DT;
    G.burst_hint = maxf(0, G.burst_hint - DT);
    G.shake = approach(G.shake, 0, 7);
    gfx_viewport_full();
    gfx_camera(&G.cam_play);

    switch (G.phase) {
        case PH_CARD:
            gather_and_step(false);
            if (test_active() && G.phase_t >= 1.2f && G.phase_t < 1.2f + DT) test_shot("stage_card");
            if (G.phase_t > 0.5f && G.phase_t < 2.4f && skip_pressed()) G.phase_t = 2.4f;
            if (G.phase_t > 2.8f) { G.phase = PH_COUNT; G.phase_t = 0; G.count_t = -0.5f; }
            break;
        case PH_COUNT:
            G.count_t += DT;
            gather_and_step(false);
            if (test_active() && G.count_t >= 1.3f && G.count_t < 1.3f + DT && !G.ladder) test_shot("countdown");
            if (G.count_t >= 3.0f) { G.phase = PH_PLAY; G.phase_t = 0; }
            break;
        case PH_PLAY:
            G.count_t += DT;
            G.play_frames++;
            G.time_left = maxf(0, G.match_time - G.play_frames * DT);
            if (G.play_frames == G.pause_at && G.pause_state == 0) G.pause_state = 1;
            if (G.pause_state == 3) {
                G.pause_state = 4;
                test_log("pause: resumed after %d paused frames", G.paused_draws);
            }
            if (G.pause_state == 4 && G.pl[0].bombs > G.pause_bombs) {
                G.pause_state = 5;
                test_log("pause: the interrupted throw landed its bomb after resuming");
            }
            if (G.play_frames == G.dc_at) for (int i = 0; i < G.n; i++) if (G.bot[i]) { sim_connect(G.setup.pad[i], false); break; }
            if (G.play_frames == G.rc_at) for (int i = 0; i < G.n; i++) if (G.bot[i]) { sim_connect(G.setup.pad[i], true); break; }
            gather_and_step(true);
            step_bombs();
            process_loops();
            step_pickups();
            refresh_pct();
            fun_metrics();
            check_invariants();
            if (G.final_t < 0 && G.time_left <= FINAL_TIME && G.match_time > 25) {
                G.final_t = 0;
            }
            if (G.final_t >= 0) G.final_t += DT;
            if (test_active()) {
                if (G.play_frames == 6 * 60) test_shot("early");
                if (!G.ladder && G.play_frames == 37 * 60 + 30) test_shot("mid");
                if (G.final_t >= 0.75f && G.final_t < 0.75f + DT && !G.ladder) test_shot("final_ten");
            }
            if (G.play_frames >= (int)(G.match_time * 60 + 0.5f)) {
                G.time_left = 0;
                G.phase = PH_TIMEUP;
                G.phase_t = 0;
                G.banner_t = 0;
                sfx_play(SFX_WHISTLE, 0.9f, 1.0f, 0);
                if (G.ladder) sfx_play(SFX_TIMEUP, 0.9f, 1.0f, 0);
                else music_finish();
                for (int i = 0; i < G.n; i++) { G.pl[i].dash_t = 0; G.pl[i].throw_t = 0; }
            }
            break;
        case PH_TIMEUP: {
            gather_and_step(false);
            bool flying = false;
            for (int k = 0; k < MAX_BOMBS; k++) flying |= G.bombs[k].alive;
            step_bombs();
            process_loops();
            refresh_pct();
            if (test_active() && G.phase_t >= 0.6f && G.phase_t < 0.6f + DT && !G.ladder) test_shot("timeup");
            if ((G.phase_t > 1.5f || (G.phase_t > 1.0f && skip_pressed())) && !flying) end_of_play();
            break;
        }
        case PH_TALLY: {
            float t = G.phase_t, rv = tally_reveal_time();
            float best = 0;
            for (int i = 0; i < G.n; i++) best = maxf(best, G.pct[i]);
            float rate = maxf(best, 1) / TALLY_BARS, shown_max = 0;
            for (int i = 0; i < G.n; i++) {
                G.shown[i] = clampf((t - TALLY_RISE) * rate, 0, G.pct[i] + 0.01f);
                shown_max = maxf(shown_max, G.shown[i]);
                G.pl[i].yaw = approach_angle(G.pl[i].yaw, i == lone_winner() ? G.hero_a : 0, 5);
                G.pl[i].speed = approach(G.pl[i].speed, 0, 8);
            }
            int tick = (int)(shown_max / 2.5f);
            if (t > TALLY_RISE && tick != G.tick_last && shown_max < best) {
                G.tick_last = tick;
                sfx_play(SFX_TICK, 0.55f, 0.8f + shown_max / 60.0f, 0);
            }
            if (!G.revealed && t >= rv) {
                G.revealed = true;
                if (lone_winner() >= 0) G.hero_a = hero_angle(&G.pl[lone_winner()]);
                sfx_play(SFX_FANFARE, 0.9f, 1.0f, 0);
                sfx_play(SFX_CHEER, 0.8f, 1.0f, 0);
                world_life_react(LIFE_APPLAUSE);
                for (int i = 0; i < G.n; i++) {
                    if (!((G.winner_mask >> i) & 1)) continue;
                    Player* p = &G.pl[i];
                    fxb(FX_CONFETTI, W(p->x, PEB_SCALE * 1.6f, p->z), 70, 7.0f, WHITE, 0.3f);
                    p->pose.squash = 0.3f;
                    sfx_play(SFX_VOICE_YAY, 0.8f, peb_voice(&G.setup.peb[i]), 0);
                    rumble(i, 20);
                }
            }
            if (G.revealed && ((int)(t * 60) % 20) == 0)
                for (int i = 0; i < G.n; i++)
                    if ((G.winner_mask >> i) & 1)
                        fxb(FX_CONFETTI, W(G.pl[i].x + rng_range(&G.rng, -2, 2), 6.0f, G.pl[i].z + rng_range(&G.rng, -2, 2)), 8, 2.0f, WHITE, 0.26f);
            if (test_active() && t >= TALLY_RISE + TALLY_BARS * 0.55f && t < TALLY_RISE + TALLY_BARS * 0.55f + DT) test_shot("tally");
            float hold = lone_winner() >= 0 ? HERO_AT + HERO_IN + HERO_HOLD : 1.6f;
            if (test_active() && t >= rv + hold - 1.0f && t < rv + hold - 1.0f + DT) test_shot("winner");
            if (t >= rv + hold || (t > rv + 0.5f && skip_pressed())) G.finished = true;
            else if (t > 0.3f && t < rv && skip_pressed()) G.phase_t = rv;
            break;
        }
        case PH_RESULT:
            for (int i = 0; i < G.n; i++) G.pl[i].yaw = approach_angle(G.pl[i].yaw, 0, 5);
            if (test_active() && G.phase_t >= 1.4f && G.phase_t < 1.4f + DT) test_shot("stage_result");
            if (G.phase_t > 3.4f || (G.phase_t > 1.2f && skip_pressed())) {
                if (G.curve && !G.stage_won && ++G.stage_tries < 3) { fx_clear(); start_stage(); break; }
                if (G.curve && !G.stage_won) test_log("ladder: stage %d not cleared in 3 tries, moving on", G.stage + 1);
                if (G.curve) {
                    G.stage_tries = 0;
                    if (++G.stage >= LADDER_LEN || --G.stages_left <= 0) { G.phase = PH_LADDER_END; G.phase_t = 0; break; }
                    fx_clear();
                    start_stage();
                    break;
                }
                if (G.stage_won) {
                    G.stage++;
                    G.stages_left--;
                    if (G.stage >= LADDER_LEN || G.stages_left <= 0) { G.phase = PH_LADDER_END; G.phase_t = 0; break; }
                } else if (--G.lives <= 0) {
                    G.phase = PH_LADDER_END;
                    G.phase_t = 0;
                    break;
                }
                fx_clear();
                start_stage();
            }
            break;
        case PH_LADDER_END:
            if (G.phase_t < DT * 1.5f) {
                bool all = G.best_stage >= LADDER_LEN;
                // the card would cut whoever stands behind it: the player in front of it, rivals at the far curb
                static const float AT[MAX_PLAYERS][2] = {{4.6f, 4.6f}, {-6.8f, -6.8f}, {-4.4f, -7.6f}, {-7.6f, -4.4f}};
                for (int i = 0; i < G.n; i++) { G.pl[i].x = AT[i][0]; G.pl[i].z = AT[i][1]; G.pl[i].yaw = 0.7f; }
                sfx_play(all ? SFX_FANFARE : SFX_WHISTLE, 0.8f, 1.0f, 0);
                if (!all) music_finish();
                if (all) fxb(FX_CONFETTI, W(G.pl[0].x, PEB_SCALE * 1.6f, G.pl[0].z), 80, 7.0f, WHITE, 0.3f);
                if (test_active()) test_log("ladder: finished, stages cleared %d (best stage %d of %d), tries left %d", G.cleared, G.best_stage, LADDER_LEN, G.lives);
            }
            if (test_active() && G.phase_t >= 1.2f && G.phase_t < 1.2f + DT) test_shot("ladder_end");
            if (G.phase_t > 3.6f || (G.phase_t > 1.0f && skip_pressed())) G.finished = true;
            break;
    }
    if (G.fuzz && G.phase != PH_PLAY) check_invariants();
    for (int i = 0; i < G.n; i++)
        for (int k = 0; k < 2; k++)
            if (G.calls[i][k].alive && (G.calls[i][k].age += DT) > 1.3f) G.calls[i][k].alive = false;
    for (int i = 0; i < G.n; i++) update_pose(i);
    // the fountain runs in the leader's paint
    bool led = G.leader >= 0 && G.phase != PH_CARD && G.phase != PH_COUNT;
    GXColor pc = led ? paint_color(G.leader) : WHITE;
    float to[3] = {lerpf(FOUNTAIN[0], pc.r, led ? 0.78f : 0), lerpf(FOUNTAIN[1], pc.g, led ? 0.78f : 0), lerpf(FOUNTAIN[2], pc.b, led ? 0.78f : 0)};
    for (int k = 0; k < 3; k++) G.water[k] = approach(G.water[k], to[k], 3.0f);
    if ((int)(G.phase_t * 60) % 3 == 0 && G.layout != L_GARDEN) {
        float a = rng_range(&G.rng, 0, TAU_F);
        fxs(FX_SPLASH, W(0, 1.75f, 0), v3(cosf(a) * 0.9f, 2.2f, sinf(a) * 0.9f), color_lerp(water_color(), WHITE, 0.55f), 0.13f, 0.55f);
    }
    {
        u64 t0 = prof_now();
        grid_upload();
        prof_add(PF_UPLOAD, t0);
    }
    for (int k = 0; k < PF_COUNT; k++) { s_prof_max[k] = maxf(s_prof_max[k], g_prof[k]); g_prof[k] = 0; }
    // determinism: everything that drives the simulation, every step
    if (test_active()) {
        test_digest_u32((u32)G.phase);
        test_digest_u32((u32)G.play_frames);
        test_digest_u32(G.rng.s);
        test_digest_f32(G.time_left);
        for (int i = 0; i < G.n; i++) {
            const Player* p = &G.pl[i];
            float f[] = {p->x, p->z, p->vx, p->vz, p->kx, p->kz, p->yaw, p->ink, p->super, p->stun_t, p->bomb_cd, p->dash_cd};
            test_digest(f, sizeof f);
            test_digest_u32((u32)grid_count(i));
        }
        for (int k = 0; k < MAX_BOMBS; k++)
            if (G.bombs[k].alive) { test_digest_f32(G.bombs[k].x1); test_digest_f32(G.bombs[k].z1); test_digest_f32(G.bombs[k].t); }
    }
    return G.finished;
}

// ---------------------------------------------------------------- drawing

static void draw_decals(void) {
    art_decal_begin();
    bool play = G.phase == PH_PLAY || G.phase == PH_COUNT || G.phase == PH_TIMEUP;
    for (int i = 0; i < G.n && play; i++) {
        Player* p = &G.pl[i];
        V3 c = W(p->x, 0.03f, p->z);
        GXColor col = PLAYER_COLORS[i];
        float r0 = 0.66f, r1 = 0.79f;
        // a crisp white ring keeps each peb readable on its own color; it fills as the burst charges
        art_ground_ring(c, r0, r1, 0, TAU_F, rgba(255, 255, 255, 235));
        if (p->super >= 1) {
            float pulse = 0.5f + 0.5f * sinf(G.phase_t * 9);
            art_ground_disc(c, 1.1f, with_alpha(col, 0.2f + 0.15f * pulse));
            art_ground_ring(c, r0 - 0.05f, r1 + 0.08f, 0, TAU_F, col);
            for (int k = 0; k < 4; k++) {
                float a = G.phase_t * 3 + k * PI_F * 0.5f;
                art_ground_ring(c, r1 + 0.14f, r1 + 0.26f, a - 0.3f, a + 0.3f, with_alpha(WHITE, 0.6f + 0.4f * pulse));
            }
        } else if (p->super > 0.01f) {
            art_ground_ring(c, r0 + 0.03f, r1 - 0.03f, 0, p->super * TAU_F, col);
        }
    }
    for (int k = 0; k < MAX_PICKUPS; k++) {
        const Pickup* pk = &G.pk[k];
        if (!pk->alive) continue;
        float a = saturate(pk->t / 0.42f) * (pk->life - pk->t < 2 ? 0.5f + 0.5f * sinf(pk->t * 14) : 1);
        art_ground_disc(W(pk->x, 0.03f, pk->z), 1.0f, rgba(255, 250, 220, (u8)(120 * a)));
        art_ground_ring(W(pk->x, 0.03f, pk->z), 0.8f, 0.88f, 0, TAU_F, rgba(255, 255, 255, (u8)(200 * a)));
    }
    for (int k = 0; k < MAX_BOMBS; k++) {
        const Bomb* b = &G.bombs[k];
        if (!b->alive) continue;
        float u = saturate(b->t / b->dur);
        float r = (b->mega ? MEGA_R : SPLAT_R) * (0.35f + 0.25f * (1 - u));
        art_ground_reticle(W(b->x1, 0.035f, b->z1), r, b->t * 4, with_alpha(PLAYER_COLORS[b->owner], 0.35f + 0.5f * u));
    }
    // each human's landing reticle; its outer ring doubles as the ink gauge
    if (G.phase == PH_PLAY)
        for (int i = 0; i < G.n; i++) {
            Player* p = &G.pl[i];
            if (!is_human(i) || !p->ptr_ok || p->stun_t > 0) continue;
            V3 c = W(p->aim_x, 0.04f, p->aim_z);
            bool low = p->ink < BOMB_COST;
            float r = p->mega ? 0.75f : 0.5f;
            GXColor col = low ? rgba(255, 255, 255, 110) : with_alpha(PLAYER_COLORS[i], 0.95f);
            if (p->empty_t > 0) col = rgba(255, 70, 70, (u8)(255 * minf(1, 0.4f + 2 * p->empty_t)));
            art_ground_ring(c, r * 1.05f, r * 1.3f, 0, TAU_F, rgba(255, 255, 255, 110));
            art_ground_ring(c, r * 1.05f, r * 1.3f, 0, p->ink * TAU_F, col);
            for (int k = 0; k < 3; k++) {
                float th = k * TAU_F / 3 + G.phase_t * 2.0f;
                art_ground_ring(c, r * 0.45f, r * 0.8f, th - 0.25f, th + 0.25f, col);
            }
        }
    art_decal_end();
}

static void draw_world(void) {
    Camera cam;
    current_camera(&cam);
    G.cam = cam;
    // real silhouettes for the characters, rendered before the scene camera
    int sh[MAX_PLAYERS];
    Mtx pm[MAX_PLAYERS];
    for (int i = 0; i < G.n; i++) {
        Player* p = &G.pl[i];
        float s = PEB_SCALE;
        if (G.phase == PH_TALLY && G.revealed && ((G.winner_mask >> i) & 1)) s *= 1 + 0.3f * ease_out_cubic((G.phase_t - tally_reveal_time()) * 2.5f);
        float k = G.phase == PH_CARD && i == 2 ? 0.68f : 1;   // the near corner is under the screen edge on a stage card
        mtx_trs(pm[i], W(p->x * k, 0, p->z * k), p->yaw + g_arena_yaw, v3_scale(v3(s, s, s), ARENA_S));
        sh[i] = gfx_shadow_begin(W(p->x * k, s * 0.55f, p->z * k), s * 0.7f * ARENA_S);
        if (sh[i] >= 0) {
            peb_draw_lod(&G.setup.peb[i], &p->pose, pm[i], 1);
            gfx_shadow_end();
        }
    }
    gfx_viewport_full();
    gfx_camera(&cam);
    world_draw_sky();
    // the floor first: the island under it is then dropped before it is textured
    art_draw_floor(G.org);
    world_draw_island();
    art_draw_arena(G.org, G.phase_t + G.count_t);
    grid_draw(G.org);
    draw_decals();
    art_prop_shadows(G.org, G.obs, G.nobs);
    art_draw_obstacles(G.org, G.obs, G.nobs, G.phase_t, water_color());
    for (int i = 0; i < G.n; i++) {
        // both calls lift the shadow 3 cm themselves; keep it just clear of the paint
        if (sh[i] >= 0) gfx_shadow_cast(sh[i], G.org.y - 0.016f, 0.5f);
        float k = G.phase == PH_CARD && i == 2 ? 0.68f : 1;
        gfx_shadow_blob(W(G.pl[i].x * k, -0.028f, G.pl[i].z * k), 0.3f * PEB_SCALE * ARENA_S, 0.45f);
    }
    for (int k = 0; k < MAX_BOMBS; k++) {
        const Bomb* b = &G.bombs[k];
        if (!b->alive) continue;
        V3 bp = bomb_pos(b);
        float h = (bp.y - G.org.y) / ARENA_S;
        gfx_shadow_blob(v3(bp.x, G.org.y - 0.016f, bp.z), (b->mega ? 0.55f : 0.32f) * (1 - 0.1f * minf(h, 5)) * ARENA_S, 0.55f - 0.06f * minf(h, 5));
    }
    for (int k = 0; k < MAX_PICKUPS; k++)
        if (G.pk[k].alive) gfx_shadow_blob(W(G.pk[k].x, -0.026f, G.pk[k].z), 0.42f * ARENA_S, 0.4f * saturate(G.pk[k].t / 0.42f));

    for (int i = 0; i < G.n; i++) {
        Player* p = &G.pl[i];
        // four people are all there is to look at: full detail whatever their size on screen
        peb_draw_lod(&G.setup.peb[i], &p->pose, pm[i], 0);
        bool roll = p->roller_t > 0 && G.phase == PH_PLAY;
        if (roll) art_draw_roller(W(p->x, 0, p->z), p->yaw + g_arena_yaw, i, p->roll_in);
        if (p->mega > 0) {
            // in the arms, or slung behind while the roller has them
            float d = roll ? -0.56f : 0.64f;
            art_draw_bomb(W(p->x + sinf(p->yaw) * d, 1.12f + 0.05f * sinf(p->pose.t * 9) * saturate(p->speed), p->z + cosf(p->yaw) * d), i, p->yaw, 1.45f, 0, true);
        }
    }
    for (int k = 0; k < MAX_BOMBS; k++) {
        const Bomb* b = &G.bombs[k];
        if (!b->alive) continue;
        float u = b->t / b->dur;
        float vy = 4 * b->h * (1 - 2 * u) / b->dur;
        art_draw_bomb(bomb_pos(b), b->owner, b->spin, b->mega ? 1.7f : 1.0f, clampf(fabsf(vy) * 0.03f, 0, 0.3f), b->mega);
    }
    for (int k = 0; k < MAX_PICKUPS; k++) {
        const Pickup* pk = &G.pk[k];
        if (!pk->alive) continue;
        float u = saturate(pk->t / 0.42f);
        float y = lerpf(7.0f, 0.75f, ease_in_cubic(u)) + (u >= 1 ? 0.1f * sinf(pk->t * 3) : 0);
        bool blink = pk->life - pk->t < 2 && ((int)(pk->t * 12) & 1);
        if (!blink) art_draw_pickup(W(pk->x, y, pk->z), pk->kind, pk->t, 1.0f);
    }
    world_draw_sea(0);
    fx_draw();
}

// ---- 2d: broadcast-style bars and panels ----

static void skew_bar(float x, float y, float w, float h, GXColor c, float a) {
    d2_skew_rect(x, y, w, h, h * 0.28f, with_alpha(c, a));
}

static void draw_tally(void) {
    float t = G.phase_t, rv = tally_reveal_time();
    char lbl[MAX_PLAYERS][12];
    const char* labels[MAX_PLAYERS] = {0};
    for (int i = 0; i < G.n; i++) {
        pct_text(lbl[i], sizeof lbl[i], mini((int)(G.shown[i] * 100), cents(i)));
        labels[i] = lbl[i];
    }
    hud_scores(&G.setup, labels, G.revealed ? G.winner_mask : 0);
    if (!G.revealed) return;
    float a = ease_out_cubic(saturate((t - rv) / 0.25f));
    char buf[40];
    int nw = 0, w = 0;
    for (int i = 0; i < G.n; i++) if ((G.winner_mask >> i) & 1) { nw++; w = i; }
    if (nw > 1) snprintf(buf, sizeof buf, "TIE GAME");
    else {
        snprintf(buf, sizeof buf, "%s WINS", G.setup.peb[w].name);
        for (char* c = buf; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
    }
    GXColor c = nw > 1 ? rgb(230, 160, 20) : PLAYER_COLORS_DARK[w];
    text_font(FONT_DISPLAY);
    float tw = text_width(buf, 44) + 64, bx = UI_W * 0.5f - tw * 0.5f, by = UI_SAFE_Y + 4 - (1 - a) * 20;
    d2_shadow(bx, by + 5, tw, 54, 4, 12, rgba(0, 10, 30, (u8)(90 * a)));
    skew_bar(bx, by, tw, 54, c, a);
    skew_bar(bx + tw - 6, by, 14, 54, WHITE, a * 0.9f);
    text_draw(buf, UI_W * 0.5f, by + 27, 44, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
    text_font(FONT_UI);
}

// ladder cards: stage intro, stage result and the ladder summary
static void card_panel(float a, float* x, float* y, float w, float h) {
    // results sit beside the top-down map; intros take the middle
    *x = G.phase == PH_RESULT ? UI_W - w - 30 : UI_W * 0.5f - w * 0.5f;
    *y = UI_H * 0.5f - h * 0.5f - 10 + (1 - a) * 24;
    d2_shadow(*x, *y + 8, w, h, 6, 22, rgba(0, 10, 40, (u8)(100 * a)));
    d2_rrect(*x, *y, w, h, 6, rgba(250, 251, 253, (u8)(250 * a)));
}

static void draw_stage_card(void) {
    const Stage* st = &LADDER[G.stage];
    float a = ease_out_cubic(saturate(G.phase_t / 0.35f)) * (1 - smoothstep(2.4f, 2.8f, G.phase_t));
    float x, y, w = 470, h = 230;
    GXColor ink = rgb(40, 46, 64);
    card_panel(a, &x, &y, w, h);
    char buf[64];
    snprintf(buf, sizeof buf, "STAGE %d / %d", G.stage + 1, LADDER_LEN);
    skew_bar(x - 12, y + 18, 190, 36, CORAL, a);
    text_font(FONT_DISPLAY);
    text_draw(buf, x + 10, y + 36, 26, ALIGN_LEFT, with_alpha(WHITE, a), NO_OUTLINE);
    snprintf(buf, sizeof buf, "%s", st->name);
    for (char* c = buf; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
    text_draw(buf, x + 28, y + 86, 48, ALIGN_LEFT, with_alpha(ink, a), NO_OUTLINE);
    text_font(FONT_UI);
    text_draw(st->brief, x + 28, y + 126, text_fit(st->brief, 19, w - 56), ALIGN_LEFT, rgba(40, 46, 64, (u8)(200 * a)), NO_OUTLINE);
    d2_rect(x + 28, y + 148, w - 56, 1, rgba(40, 46, 64, (u8)(40 * a)));
    if (st->nrivals == 0) snprintf(buf, sizeof buf, "GOAL  %.0f%% in %.0f s", st->target, st->time);
    else snprintf(buf, sizeof buf, "GOAL  win with %.0f%%+ in %.0f s", st->target, st->time);
    text_font(FONT_DISPLAY);
    text_draw(buf, x + 28, y + 172, 26, ALIGN_LEFT, with_alpha(ink, a), NO_OUTLINE);
    text_font(FONT_UI);
    char rival[3][48];
    float rx = x + 28, tw = 1;
    for (int k = 0; k < st->nrivals; k++) {
        static const char* SKN[3] = {"Easy", "Normal", "Hard"};
        snprintf(rival[k], sizeof rival[k], "%s  %s %s", G.setup.peb[k + 1].name, SKN[st->skill[k]], ai_arch_name(st->arch[k]));
        tw += text_width(rival[k], 15);
    }
    float rs = 15 * minf(1, (w - 36 - st->nrivals * 34) / tw);
    for (int k = 0; k < st->nrivals; k++) {
        skew_bar(rx, y + 194, 8, 22, PLAYER_COLORS[k + 1], a);
        text_draw(rival[k], rx + 14, y + 205, rs, ALIGN_LEFT, rgba(40, 46, 64, (u8)(220 * a)), NO_OUTLINE);
        rx += text_width(rival[k], rs) + 34;
    }
    for (int k = 0; k < 3; k++) {
        float px = x + w - 30 - k * 22, py = y + 36;
        d2_circle(px, py, 7, k < G.lives ? with_alpha(CORAL, a) : rgba(40, 46, 64, (u8)(40 * a)));
    }
}

static void draw_stage_result(void) {
    const Stage* st = &LADDER[G.stage];
    float a = ease_out_cubic(saturate((G.phase_t - 0.5f) / 0.35f)) * (1 - smoothstep(3.0f, 3.4f, G.phase_t));
    if (a <= 0) return;
    float x, y, w = minf(400, UI_W * 0.44f), h = 160;
    GXColor ink = rgb(40, 46, 64);
    card_panel(a, &x, &y, w, h);
    GXColor c = signal_color(G.stage_won ? rgb(30, 170, 100) : CORAL);
    skew_bar(x - 12, y + 18, minf(230, w * 0.52f), 46, c, a);
    text_font(FONT_DISPLAY);
    text_draw(G.stage_won ? "CLEARED" : "MISSED", x + 12, y + 41, 38, ALIGN_LEFT, with_alpha(WHITE, a), NO_OUTLINE);
    char buf[64];
    pct_text(buf, sizeof buf, cents(0));
    text_draw(buf, x + w - 28, y + 42, 42, ALIGN_RIGHT, with_alpha(ink, a), NO_OUTLINE);
    text_font(FONT_UI);
    if (st->nrivals) {
        char rv[16];
        pct_text(rv, sizeof rv, best_rival());
        snprintf(buf, sizeof buf, "Target %.0f%%   Best rival %s", st->target, rv);
    } else snprintf(buf, sizeof buf, "Target %.0f%%", st->target);
    text_draw(buf, x + 28, y + 96, text_fit(buf, 19, w - 48), ALIGN_LEFT, rgba(40, 46, 64, (u8)(200 * a)), NO_OUTLINE);
    if (!G.stage_won) snprintf(buf, sizeof buf, G.lives > 2 ? "%d tries left" : G.lives == 2 ? "1 try left" : "Last try used", G.lives - 1);
    else snprintf(buf, sizeof buf, G.stage + 1 < LADDER_LEN ? "Next: %s" : "Ladder clear", G.stage + 1 < LADDER_LEN ? LADDER[G.stage + 1].name : "");
    text_draw(buf, x + 28, y + 128, 19, ALIGN_LEFT, with_alpha(ink, a), NO_OUTLINE);
}

static void draw_ladder_end(void) {
    float a = ease_out_cubic(saturate(G.phase_t / 0.35f));
    float x, y, w = 440, h = 170;
    GXColor ink = rgb(40, 46, 64);
    card_panel(a, &x, &y, w, h);
    bool all = G.best_stage >= LADDER_LEN;
    skew_bar(x - 12, y + 18, 280, 44, all ? rgb(30, 170, 100) : NAVY, a);
    text_font(FONT_DISPLAY);
    text_draw(all ? "LADDER CLEAR" : "LADDER OVER", x + 12, y + 40, 32, ALIGN_LEFT, with_alpha(WHITE, a), NO_OUTLINE);
    char buf[48];
    snprintf(buf, sizeof buf, "%d / %d", G.best_stage, LADDER_LEN);
    text_draw(buf, x + 28, y + 108, 60, ALIGN_LEFT, with_alpha(ink, a), NO_OUTLINE);
    text_font(FONT_UI);
    text_draw("stages cleared", x + 30 + 170, y + 112, 20, ALIGN_LEFT, rgba(40, 46, 64, (u8)(180 * a)), NO_OUTLINE);
    // the ladder as a strip of pips
    for (int k = 0; k < LADDER_LEN; k++) {
        float px = x + 30 + k * ((w - 60) / (LADDER_LEN - 1)), py = y + 146;
        d2_circle(px, py, 6, k < G.best_stage ? with_alpha(CORAL, a) : rgba(40, 46, 64, (u8)(40 * a)));
    }
}

static void draw_ladder_hud(void) {
    const Stage* st = &LADDER[G.stage];
    float x = UI_SAFE_X, y = UI_SAFE_Y, w = 210, h = 50;
    d2_shadow(x, y + 3, w, h, 4, 8, rgba(0, 10, 30, 60));
    d2_rrect(x, y, w, h, 4, rgba(250, 251, 253, 240));
    skew_bar(x - 6, y, 70, 22, NAVY, 1);
    char buf[32];
    snprintf(buf, sizeof buf, "STAGE %d", G.stage + 1);
    text_font(FONT_DISPLAY);
    text_draw(buf, x + 4, y + 11, 17, ALIGN_LEFT, WHITE, NO_OUTLINE);
    snprintf(buf, sizeof buf, "%d%%", cents(0) / 100);
    bool hit = cents(0) >= (int)(st->target * 100);
    text_draw(buf, x + w - 12, y + 16, 26, ALIGN_RIGHT, hit ? signal_color(rgb(30, 160, 90)) : rgb(40, 46, 64), NO_OUTLINE);
    text_font(FONT_UI);
    snprintf(buf, sizeof buf, st->must_win ? "Win, %.0f%%+" : "Reach %.0f%%", st->target);
    text_draw(buf, x + 80, y + 12, 14, ALIGN_LEFT, rgb(90, 96, 116), NO_OUTLINE);
    float bx = x + 10, bw = w - 20, by = y + 34, f = saturate(G.pct[0] / maxf(st->target, 1));
    d2_rect(bx, by, bw, 7, rgba(40, 46, 64, 25));
    d2_rect(bx, by, bw * f, 7, hit ? signal_color(rgb(30, 170, 100)) : PLAYER_COLORS[0]);
}

// coaching, one thing at a time, beside the clock: anywhere lower would cover floor someone is playing on
static void draw_hint(const char* top, const char* line, float alpha) {
    if (alpha <= 0.01f) return;
    float s = 17, w = maxf(hud_glyph_text_width(top, s), hud_glyph_text_width(line, s)) + 34, h = 50;
    float x = UI_W - UI_SAFE_X - w + (1 - alpha) * 24, y = UI_SAFE_Y - 6;
    bool was = d2_safe_exempt(true);
    d2_safe_exempt(was || alpha < 1);   // slides in from the edge
    d2_skew_shadow(x - 9, y + 3, w + 9, h, 9, 0, 10, rgba(0, 16, 40, (u8)(64 * alpha)));
    d2_skew_rect(x, y, w, h, 9, rgba(255, 255, 255, (u8)(242 * alpha)));
    d2_skew_rect(x - 9, y, 6, h, 9, rgba(41, 182, 236, (u8)(255 * alpha)));
    GXColor ink = rgba(26, 32, 44, (u8)(255 * alpha));
    hud_glyph_text(top, x + 20, y + 16, s, ALIGN_LEFT, ink, NO_OUTLINE);
    hud_glyph_text(line, x + 16, y + 36, s, ALIGN_LEFT, ink, NO_OUTLINE);
    d2_safe_exempt(was);
}

enum { HINT_RUN, HINT_BOMB, HINT_DASH, HINT_LOOP, HINT_COUNT };
static void draw_hints(void) {
    static const char* HINT[HINT_COUNT][2] = {{"[PTR] Point to run", "and paint as you go"}, {"[A] Lob a paint bomb", "to cover ground fast"},
                                              {"[B] Dash into rivals", "to steal what they carry"}, {"[PTR] Run a tight loop", "to claim what's inside"}};
    if (G.burst_hint > 0) {
        draw_hint("[SHAKE] or [DPAD]", "Splash Burst", smoothstep(0, 0.3f, G.burst_hint) * smoothstep(4.5f, 4.2f, G.burst_hint));
        return;
    }
    // a match teaches all four in turn; a ladder stage only the one it is about
    static const s8 STAGE_HINT[LADDER_LEN] = {HINT_RUN, HINT_BOMB, HINT_LOOP, -1, -1, HINT_DASH, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    float t = G.play_frames * DT - 0.6f;
    int k = G.ladder ? (t < 5.0f ? STAGE_HINT[G.stage] : -1) : (int)floorf(t / 3.8f);
    if (t < 0 || k < 0 || k >= HINT_COUNT) return;
    float u = G.ladder ? t : t - k * 3.8f, len = G.ladder ? 5.0f : 3.8f;
    draw_hint(HINT[k][0], HINT[k][1], smoothstep(0, 0.25f, u) * smoothstep(len, len - 0.25f, u));
}

// a tag that would hide under the match clock sits right below it, beside the head if it would cover the face
static void tag_spot(float* x, float* y, const char* text) {
    float hw = (text_width(text, 15) + 18) * 0.5f, off = *x - UI_W * 0.5f, in = 86 + hw - fabsf(off), low = 107 - *y;
    if (in <= 0 || low <= 0) return;
    float k = saturate(in / 14);
    *x += (off < 0 ? -1 : 1) * (hw + 16) * smoothstep(4, 12, low) * k;
    *y += low * k;
}

// a small arrowhead over a head, rimmed in white so it holds on any paint
static void marker(float x, float y, GXColor c, float a) {
    d2_tri(x - 8.5f, y - 12.5f, x + 8.5f, y - 12.5f, x, y + 1.5f, with_alpha(WHITE, a * 0.95f));
    d2_tri(x - 5.6f, y - 10.8f, x + 5.6f, y - 10.8f, x, y - 1.6f, with_alpha(c, a));
}

static void draw_hud(void) {
    d2_begin();
    text_font(FONT_UI);
    if (G.flash_t > 0) d2_rect(0, 0, UI_W, UI_H, with_alpha(G.flash_col, G.flash_t / 0.22f * 0.3f));
    bool show_play = G.phase == PH_COUNT || G.phase == PH_PLAY || G.phase == PH_TIMEUP;
    if (show_play) {
        // every world-anchored tag and callout goes through labels so nothing overlaps
        labels_begin();
        float intro = G.phase == PH_COUNT ? 1 : 1 - smoothstep(2.5f, 3.5f, G.play_frames * DT);
        for (int i = 0; i < G.n; i++) {
            Player* p = &G.pl[i];
            float ux, uy;
            if (!gfx_project(W(p->x, PEB_SCALE * 1.1f + 0.2f, p->z), &ux, &uy)) continue;
            // people keep their tag. a cpu introduces itself, then wears just a marker in its color
            char tag[24];
            if (is_human(i)) snprintf(tag, sizeof tag, p->super >= 1 && G.phase == PH_PLAY ? "P%d  Burst ready" : "P%d", i + 1);
            else snprintf(tag, sizeof tag, "%s", G.setup.peb[i].name);
            float a = is_human(i) ? 1 : intro;
            if (a < 1) marker(ux, uy - 3, PLAYER_COLORS[i], 1 - a);
            uy += 8;
            tag_spot(&ux, &uy, tag);
            labels_add(i, ux, uy, tag, PLAYER_COLORS_DARK[i], WHITE, is_human(i) ? 3 : 2, 0.95f * a);
        }
        for (int i = 0; i < G.n; i++)
            for (int k = 0; k < 2; k++) {
                const Callout* c = &G.calls[i][k];
                float ux, uy, age = c->age;
                if (!c->alive || !gfx_project(W(c->x, 1.8f + age * 1.1f, c->z), &ux, &uy)) continue;
                char text[24];
                if (c->text && c->gain >= 0.05f) snprintf(text, sizeof text, "%s +%.1f%%", c->text, c->gain);
                else if (c->text) snprintf(text, sizeof text, "%s", c->text);
                else snprintf(text, sizeof text, "+%.1f%%", c->gain);
                float a = saturate(age / 0.12f) * (1 - smoothstep(0.95f, 1.3f, age));
                labels_add(10 + i * 2 + k, ux, maxf(uy, 106), text, c->text ? NAVY : PLAYER_COLORS_DARK[i], c->text ? PLAYER_COLORS[i] : WHITE, 1, a);
            }
        labels_draw();
        char lbl[MAX_PLAYERS][12];
        const char* labels[MAX_PLAYERS] = {0};
        int mask = 0;
        float best = 0;
        for (int i = 0; i < G.n; i++) best = maxf(best, G.pct[i]);
        for (int i = 0; i < G.n; i++) {
            snprintf(lbl[i], sizeof lbl[i], "%d%%", cents(i) / 100);
            labels[i] = lbl[i];
            // neck and neck shares the crown while the clock runs; afterwards it is exact
            if (best >= 0.5f && G.pct[i] >= best - (G.phase == PH_PLAY ? 0.05f : 0.001f)) mask |= 1 << i;
        }
        hud_scores(&G.setup, labels, mask);
        // on 4:3 the stage panel stands where the last seconds would count
        (G.ladder && UI_W < 700 ? hud_timer : hud_timer_aside)(G.phase == PH_COUNT ? G.match_time : G.time_left);
        if (G.ladder) draw_ladder_hud();
        if (G.count_t < 4.2f) hud_countdown(G.count_t);
        bool any_human = false;
        for (int i = 0; i < G.n; i++) any_human |= is_human(i);
        if (any_human && G.phase == PH_PLAY) draw_hints();
        for (int i = 0; i < G.n; i++) {
            Player* p = &G.pl[i];
            if (is_human(i) && p->ptr_ok && G.phase != PH_TIMEUP) d2_pointer(p->ptr_x, p->ptr_y, i, p->press, 1);
        }
    } else if (G.phase == PH_TALLY) {
        draw_tally();
    } else if (G.phase == PH_CARD) {
        draw_stage_card();
    } else if (G.phase == PH_RESULT) {
        draw_stage_result();
    } else if (G.phase == PH_LADDER_END) {
        draw_ladder_end();
    }
    hud_banner("TIME UP", G.banner_t, CORAL);
    // autotest only: the menu emblem at card sizes, on light and dark backgrounds
    if (test_active() && test_get_int("icon", 0) && G.phase == PH_COUNT) {
        d2_rrect(20, 90, 330, 170, 8, rgb(246, 247, 250));
        d2_rrect(360, 90, 170, 170, 8, NAVY);
        art_icon(110, 175, 150, G.count_t);
        art_icon(260, 175, 80, G.count_t);
        art_icon(445, 175, 130, G.count_t);
    }
    text_font(FONT_UI);
}

static void draw(void) {
    // pause probe: while devrun holds the match paused only draw runs, so it releases + and presses it again
    if (G.pause_state == 2 || G.pause_state == 3) {
        int ch = G.setup.pad[0];
        G.paused_draws++;
        if (G.paused_draws == 30) sim_hold(ch, 0);
        if (G.paused_draws == 90) { sim_hold(ch, BTN_PLUS); G.pause_state = 3; }
        if (G.paused_draws == 91) sim_hold(ch, 0);
    }
    u64 t0 = prof_now();
    draw_world();
    draw_hud();
    float ms = ticks_to_microsecs(gettime() - t0) / 1000.0f;
    s_prof_max[PF_DRAW] = maxf(s_prof_max[PF_DRAW], ms);
}

// ---------------------------------------------------------------- results

static void results(MatchResult* r) {
    memset(r, 0, sizeof *r);
    r->record_score = -1;
    if (G.ladder) {
        // the ladder reports how far up it you got
        snprintf(r->stat_name, sizeof r->stat_name, "Stages");
        r->score[0] = G.best_stage;
        snprintf(r->label[0], sizeof r->label[0], "%d of %d", G.best_stage, LADDER_LEN);
        if (G.setup.human[0] && G.auto_t[0] < 3.0f) r->record_score = G.best_stage;
        return;
    }
    // matches rank by floor cells held; the record is the ladder's (one unit per game)
    snprintf(r->stat_name, sizeof r->stat_name, "Territory");
    for (int i = 0; i < G.n; i++) {
        r->score[i] = grid_count(i);
        pct_text(r->label[i], sizeof r->label[i], cents(i));
    }
}

// records and medal targets are challenge ladder stages cleared
static void format_score(int score, char* out, int n) { snprintf(out, n, "%d of %d", score, LADDER_LEN); }

static void icon(float cx, float cy, float size, float t) { art_icon(cx, cy, size, t); }

const GameDef game_paint = {
    "paint", "Paint Panic", "Own the plaza. Splat, loop and steal your way to the most floor.",
    {"[PTR] Point to run and paint", "[A] Lob a paint bomb", "[B] Dash through rivals to steal", "[SHAKE] or [DPAD] Splash Burst when charged"},
    {255, 94, 87, 255}, MUS_PAINT, 1, 4,
    init, update, draw, results, shutdown, icon, format_score,
    .goal = "Own the most floor when the clock runs out.",
    .goal_solo = "Fifteen stages, each with a goal of its own. Three tries in all.",
};
