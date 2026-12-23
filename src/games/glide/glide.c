// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// sky hoops: a hang-glider race through hoops around pebble isle, split screen for humans,
// plus a solo challenge ladder of handcrafted stages
#include "glide_int.h"
#include "../../core/audio.h"
#include "../../core/crowd.h"
#include "../../core/draw2d.h"
#include "../../core/fx.h"
#include "../../core/hud.h"
#include "../../core/input.h"
#include "../../core/mem.h"
#include "../../core/progress.h"
#include "../../core/save.h"
#include "../../core/storage.h"
#include "../../core/test.h"

#include <stdio.h>
#include <ogc/lwp_watchdog.h>

GlGame g;

// glide_prof=1 logs where the frame's cpu time goes, averaged over 300 frames
static int s_prof = -1;
static double s_prof_acc[4];
static int s_prof_n;
static u64 s_frame_t0;
static void prof_add(int slot, u64 t0) { s_prof_acc[slot] += ticks_to_microsecs(gettime() - t0); }


#define GO_T      (COUNT_FROM + 3.0f)
#define END_HOLD  2.6f
#define DNF_AFTER 20.0f
#define LADDER_MAGIC 0x474c4431u

// the ladder escalates like a missions list: learn the verbs, then combine them under pressure.
// paces are units/s with penalties in: a first-timer's good run, a decent player's usual one, then practice
static const GlStage STAGES[GL_STAGES] = {
    {"First Flight", "Fly one clean lap.", ST_TIME, 1, 0, 0, 0, 0, 1.25f, 0, 0, 0, 0, {15.0f, 22.0f, 27.0f}},
    {"Hoop Rhythm", "Off-center hoops cost 1.5 s.", ST_CHAIN, 1, 0, 0, 0, 0, 1.0f, 0, 0, 1.5f, 0, {12.0f, 15.5f, 18.5f}},
    {"Island Lap", "Two laps against the clock.", ST_TIME, 2, 0, 0, 0, 0, 1.0f, 0, 0, 0, 0, {17.0f, 22.5f, 26.5f}},
    {"Thermal Rider", "Boost is off. Ride the thermals.", ST_TIME, 1, 0, 0, 0, 1, 1.0f, 0, 0, 0, 0, {16.0f, 19.5f, 22.5f}},
    {"Duel: The Ace", "Beat a rival who flies a perfect line.", ST_DUEL, 2, 1, 1, STYLE_ACE, 0, 1.0f, 0, 0, 0, 0, {17.0f, 22.5f, 26.0f}},
    {"Star Hunt", "Each missed star costs 5 s.", ST_STARS, 1, 0, 0, 0, 0, 1.0f, 0, 0, 0, 5.0f, {10.0f, 13.5f, 16.5f}},
    {"Narrow Hoops", "Small hoops. A miss costs 4 s.", ST_PRECISION, 1, 0, 0, 0, 0, 0.65f, 0, 4.0f, 0, 0, {11.5f, 16.5f, 21.0f}},
    {"Slalom", "Weave through offset hoops.", ST_TIME, 1, 0, 0, 0, 0, 0.9f, 4.0f, 0, 0, 0, {17.0f, 22.0f, 25.5f}},
    {"Pure Lines", "Two laps, no boost.", ST_TIME, 2, 0, 0, 0, 1, 1.0f, 0, 0, 0, 0, {16.0f, 19.0f, 22.0f}},
    {"Golden Chain", "Two laps. Off-center hoops cost 2 s.", ST_CHAIN, 2, 0, 0, 0, 0, 1.0f, 0, 0, 2.0f, 0, {11.5f, 14.0f, 16.8f}},
    {"Duel: The Booster", "Outrun an aggressive booster.", ST_DUEL, 2, 1, 2, STYLE_BOOSTER, 0, 1.0f, 0, 0, 0, 0, {18.0f, 23.0f, 26.5f}},
    {"Needle", "Tiny hoops. A miss costs 5 s.", ST_PRECISION, 1, 0, 0, 0, 0, 0.5f, 0, 5.0f, 0, 0, {10.0f, 14.0f, 18.0f}},
    {"Grand Tour", "Three laps against the clock.", ST_TIME, 3, 0, 0, 0, 0, 1.0f, 0, 0, 0, 0, {17.5f, 22.5f, 26.5f}},
    {"Pack Race", "Win against three hard rivals.", ST_PACK, 0, 3, 2, 0, 0, 1.0f, 0, 0, 0, 0, {18.0f, 23.0f, 26.5f}},
    {"Sky Master", "No boost. Miss 5 s, off-center 0.5 s.", ST_PRECISION, 3, 0, 0, 0, 1, 0.6f, 0, 5.0f, 0.5f, 0, {11.0f, 15.5f, 18.3f}},
};
static const float GP_PACE[3] = {17.0f, 22.0f, 26.0f};

typedef struct { u32 magic; float best[GL_STAGES + 1]; u8 medal[GL_STAGES + 1]; } LadderSave;
static LadderSave s_save;

static bool s_ladder_read;           // s_save holds everything the card has

// what was flown without a card, or with one that was out just then, counts beside what is on it
static void ladder_load(void) {
    static u32 erased;
    if (erased != save_erased()) {
        erased = save_erased();
        s_ladder_read = false;
        memset(&s_save, 0, sizeof s_save);
    }
    if (s_ladder_read) return;
    LadderSave card;
    s_ladder_read = storage_read(SAVE_STAGES, &card, sizeof card) == (int)sizeof card && card.magic == LADDER_MAGIC;
    s_save.magic = LADDER_MAGIC;
    for (int i = 0; s_ladder_read && i <= GL_STAGES; i++) {
        u32 bits;
        memcpy(&bits, &card.best[i], sizeof bits);
        bool timed = bits && bits <= 0x45610000u;   // up to an hour; as bits, since fast math can't tell a nan
        if (timed && (s_save.best[i] <= 0 || card.best[i] < s_save.best[i])) s_save.best[i] = card.best[i];
        if (card.medal[i] <= MEDAL_GOLD && card.medal[i] > s_save.medal[i]) s_save.medal[i] = card.medal[i];
    }
}

static void ladder_store(void) {
    ladder_load();
    if (!s_ladder_read) storage_keep(SAVE_STAGES, SAVE_STAGES_UNREAD);
    s_ladder_read = storage_write(SAVE_STAGES, &s_save, sizeof s_save);
    // no checksum here: a damaged byte must not become a medal that does not exist or a time nobody can beat
    for (int i = 0; i <= GL_STAGES; i++) {
        int cs = gl_centis(s_save.best[i]);
        if (cs <= 0 || cs > 60 * 6000) s_save.best[i] = 0;
        if (s_save.medal[i] > MEDAL_GOLD) s_save.medal[i] = MEDAL_NONE;
    }
}

static bool stage_unlocked(int card) {
    if (card <= 1 || test_active()) return true;
    return s_save.medal[card - 1] > 0;
}

// ---------------------------------------------------------------- setup

static void layout_views(void) {
    int hv[MAX_PLAYERS], nh = 0;
    for (int i = 0; i < g.n; i++)
        if (g.setup.human[i]) hv[nh++] = i;
    float W = UI_W, H = UI_H;
    if (nh <= 1) {
        g.nviews = 1;
        g.view[0] = (GlView){0, 0, W, H, 1.0f, nh ? hv[0] : 0, nh == 1};
    } else if (nh == 2) {
        g.nviews = 2;
        for (int v = 0; v < 2; v++) g.view[v] = (GlView){0, v * H * 0.5f, W, H * 0.5f, 0.72f, hv[v], true};
    } else {
        g.nviews = nh;
        for (int v = 0; v < nh; v++) g.view[v] = (GlView){(v & 1) * W * 0.5f, (v >> 1) * H * 0.5f, W * 0.5f, H * 0.5f, 0.6f, hv[v], true};
    }
}

// match slots keep the pebs the menus chose (the flow already casts cpus from the sample cast,
// and the results screen names them); only extra ladder rivals are cast here
static void cast_pebs(void) {
    int count = peb_sample_count();
    int used[MAX_PLAYERS], nu = 0;
    for (int i = 0; i < g.n; i++) {
        if (i < g.setup.count) { g.peb[i] = g.setup.peb[i]; continue; }
        int pick = (int)((g.setup.seed * 7u + i * 11u) % (u32)(count > 0 ? count : 1));
        for (int tries = 0; tries < count; tries++) {
            bool dup = false;
            for (int u = 0; u < nu; u++)
                if (used[u] == pick) dup = true;
            if (!dup) break;
            pick = (pick + 1) % count;
        }
        used[nu++] = pick;
        g.peb[i] = *peb_sample(pick);
    }
}

static void start_race(int stage) {
    g.stage = stage;
    g.st = stage >= 1 ? &STAGES[stage - 1] : NULL;
    if (g.st) {
        g.n = 1 + g.st->rivals;
        for (int i = 1; i < MAX_PLAYERS; i++) g.setup.human[i] = false;
        snprintf(g.stage_name, sizeof g.stage_name, "%s", g.st->name);
        snprintf(g.stage_goal, sizeof g.stage_goal, "%s", g.st->goal);
        g.no_boost = g.st->no_boost;
    }
    g.nhumans = 0;
    for (int i = 0; i < g.n; i++)
        if (g.setup.human[i]) g.nhumans++;
    gl_course_free();
    gl_render_free();
    gl_course_build(g.setup.seed, g.st ? g.st->ring_scale : 1.0f, g.st ? g.st->slalom : 0.0f);
    if (g.st && g.st->laps > 0) gC.laps = g.st->laps;
    if (stage == 0) {
        snprintf(g.stage_name, sizeof g.stage_name, "Grand Prix");
        snprintf(g.stage_goal, sizeof g.stage_goal, "The full race against the clock, %d laps.", gC.laps);
    }
    if (g.stage >= 0) {
        // medal targets from the stage pace and this island's lap length
        for (int m = 0; m < 3; m++) g.target[m] = gC.laps * gC.lap_len / (g.st ? g.st->pace[m] : GP_PACE[m]);
        test_log("glide: stage %d '%s' laps %d targets bronze %.1f silver %.1f gold %.1f", g.stage, g.stage_name, gC.laps, g.target[0],
                 g.target[1], g.target[2]);
    }
    cast_pebs();
    gl_racers_init();
    gl_render_init();
    layout_views();
    // the island trims its own detail for split screen: 0 single view, 1 two views, 2 three or four
    world_set_detail(g.nviews <= 1 ? 0 : g.nviews == 2 ? 1 : 2);
    for (int i = 0; i < g.n; i++) {
        if (!g.setup.human[i]) continue;
        g.r[i].wind_sfx = sfx_loop(SFX_WIND, 0.0f, 1.0f);
        if (test_active()) sim_connect(g.setup.pad[i], true);
    }
    if (g.nhumans == 0) g.r[0].wind_sfx = sfx_loop(SFX_WIND, 0.0f, 1.0f);
    gl_update_places();
    memcpy(g.prev_order, g.order, sizeof g.prev_order);
    memcpy(g.cand_order, g.order, sizeof g.cand_order);
    for (int v = 0; v < g.nviews; v++) gl_cam_update(&g.view[v], 1.0f, true);
    g.phase = PH_INTRO;
    g.t = 0;
    test_log("glide: %d racers, %d humans, %d views, cpu skill %d, seed %u, stage %d", g.n, g.nhumans, g.nviews, g.setup.cpu_skill,
             (unsigned)g.setup.seed, g.stage);
}

static void init(const MatchSetup* s) {
    size_t heap0 = pi_heap_used();
    memset(&g, 0, sizeof g);
    g.setup = *s;
    g.n = clampi(s->count, 1, MAX_PLAYERS);
    g.rng.s = s->seed * 1664525u + 1013904223u;
    if (!g.rng.s) g.rng.s = 1;
    g.stage = -1;
    for (int i = 0; i < MAX_PLAYERS; i++) g.r[i].wind_sfx = -1;
    world_set_time(TIME_DAY);
    audio_ambience(AMB_SKY, false);
    audio_ambience_volume(0.8f);
    music_set_tempo(1.0f);
    ladder_load();
    g.solo_menu = g.n == 1 && s->human[0] && !s->party;
    g.fuzz = test_active() && test_get_int("fuzz", 0) != 0;
    int key = test_active() ? test_get_int("stage", -1) : -1;
    if (key >= 0) {
        start_race(clampi(key, 0, GL_STAGES));
    } else if (g.solo_menu) {
        // stage select over a slow flyby of the course
        gl_course_build(s->seed, 1.0f, 0.0f);
        cast_pebs();
        gl_racers_init();
        gl_render_init();
        layout_views();
        g.phase = PH_SELECT;
        g.sel_hover = -1;
        if (test_active()) sim_connect(s->pad[0], true);
    } else {
        start_race(-1);
    }
    // building the course is loading work; on hardware the match fades in over it
    if (test_active()) {
        test_exempt_frame();
        test_log("glide: init heap %u -> %u bytes", (unsigned)heap0, (unsigned)pi_heap_used());
    }
}

// ---------------------------------------------------------------- stage select

#define SEL_COLS 4
// the ladder fills the title-safe width; 4:3 drops the card names into the detail strip
static float sel_width(void) { return minf(782.0f, UI_W - 2 * UI_SAFE_X - 8); }
static bool sel_compact(void) { return sel_width() < 700.0f; }

static void card_rect(int c, float* x, float* y, float* w, float* h) {
    float gx = 12, gy = 10, total = sel_width() - 10;   // cards skew 10 px to the right
    *w = (total - (SEL_COLS - 1) * gx) / SEL_COLS;
    *h = sel_compact() ? 62 : 70;
    *x = UI_W * 0.5f - sel_width() * 0.5f + (c % SEL_COLS) * (*w + gx);
    *y = 86 + (c / SEL_COLS) * (*h + gy);
}

static int card_at(float px, float py) {
    for (int c = 0; c <= GL_STAGES; c++) {
        float x, y, w, h;
        card_rect(c, &x, &y, &w, &h);
        if (px >= x && px <= x + w + 10 && py >= y && py <= y + h) return c;
    }
    return -1;
}

static void select_update(void) {
    g.sel_t += DT;
    int pad = g.setup.pad[0];
    if (test_active()) {
        // the bot glides the pointer onto its card, then clicks
        int want = clampi(test_get_int("pick", 1), 0, GL_STAGES);
        float x, y, w, h;
        card_rect(want, &x, &y, &w, &h);
        float tx = x + w * 0.5f, ty = y + h * 0.5f;
        GlRacer* r = &g.r[0];
        float k = saturate(g.sel_t / 1.2f);
        r->bot_px = lerpf(UI_W * 0.5f, tx, ease_in_out(k));
        r->bot_py = lerpf(UI_H * 0.75f, ty, ease_in_out(k));
        sim_point(pad, r->bot_px, r->bot_py);
        sim_hold(pad, g.sel_t > 1.4f && g.sel_t < 1.5f ? BTN_A : 0);
        if (fabsf(g.sel_t - 1.3f) < DT * 0.5f) test_shot("stage_select");
    }
    Pad* p = &g_pad[pad];
    int hov = p->ptr_valid ? card_at(p->px, p->py) : -1;
    if (hov != g.sel_hover && hov >= 0) sfx_play(SFX_UI_MOVE, 0.5f, 1, 0);
    g.sel_hover = hov;
    if (g.sel_press > 0) {
        // the course rebuild hides behind a short fade to dark
        g.sel_fade += DT / 0.25f;
        if (g.sel_fade >= 1.0f) {
            test_exempt_frame();
            start_race(g.sel_press - 1);
            g.intro_fade = 1.0f;
        }
        return;
    }
    if ((p->down & BTN_A) && hov >= 0) {
        if (!stage_unlocked(hov)) { sfx_play(SFX_UI_ERROR, 0.7f, 1, 0); return; }
        sfx_play(SFX_UI_SELECT, 0.8f, 1, 0);
        test_log("glide: stage select picked card %d", hov);
        g.sel_press = hov + 1;
        g.sel_fade = 0;
    }
}

static void select_draw(void) {
    GlView* v = &g.view[0];
    float a = g.sel_t * 0.12f;
    V3 c = gC.center;
    v->camera.eye = v3(c.x + cosf(a) * (gC.island_r + 70), 70, c.z + sinf(a) * (gC.island_r + 70));
    v->camera.target = v3(c.x, 8, c.z);
    v->camera.up = v3(0, 1, 0);
    v->camera.fovy = 46;
    v->camera.znear = 0.5f;
    v->camera.zfar = 700;
    gl_draw_view(0);
    d2_begin();
    d2_rect_grad(0, 0, UI_W, UI_H, rgba(8, 14, 28, 200), rgba(8, 14, 28, 190));
    float sw = sel_width(), sx0 = UI_W * 0.5f - sw * 0.5f;
    bool compact = sel_compact();
    text_font(FONT_DISPLAY);
    text_draw("CHALLENGE LADDER", sx0 + 4, 46, 34, ALIGN_LEFT, WHITE, NO_OUTLINE);
    text_font(FONT_UI);
    text_draw("Sky Hoops  \xb7  solo", sx0 + sw - 4, 48, 15, ALIGN_RIGHT, rgba(200, 214, 232, 230), NO_OUTLINE);
    d2_rect(sx0 + 4, 68, sw - 8, 1.5f, rgba(255, 255, 255, 60));
    for (int ci = 0; ci <= GL_STAGES; ci++) {
        float x, y, w, h;
        card_rect(ci, &x, &y, &w, &h);
        bool hov = ci == g.sel_hover, open = stage_unlocked(ci);
        float lift = hov ? 3 : 0;
        y -= lift;
        d2_skew_shadow(x, y + 4, w, h, 10, 0, 8, rgba(0, 8, 24, 90));
        d2_skew_rect_grad(x, y, w, h, 10, hov ? rgb(255, 255, 255) : open ? rgb(244, 247, 251) : rgb(186, 194, 208),
                          hov ? rgb(226, 238, 250) : open ? rgb(226, 232, 242) : rgb(170, 180, 196));
        d2_skew_rect(x, y, 5, h, 10, ci == 0 ? rgb(41, 182, 236) : hov ? rgb(41, 182, 236) : rgba(30, 36, 50, open ? 200 : 80));
        char num[8];
        snprintf(num, sizeof num, ci == 0 ? "GP" : "%d", ci);
        text_font(FONT_DISPLAY);
        text_draw(num, x + (compact ? 26 : 30), y + h * 0.5f, compact ? 26 : 30, ALIGN_CENTER, open ? rgb(30, 36, 50) : rgba(30, 36, 50, 150), NO_OUTLINE);
        text_font(FONT_UI);
        char best[24] = "No time yet";
        bool timed = s_save.best[ci] > 0;
        if (timed) gl_format_time(best, sizeof best, s_save.best[ci]);
        GXColor note = rgba(74, 88, 110, open ? 255 : 170);
        float ms = compact ? 18 : 22, mx = x + w - (compact ? 13 : 14), my = y + h * 0.5f + 6;
        if (compact && open && !timed) {   // too narrow for one line
            text_draw("No time", x + 48, y + h * 0.5f - 7, 13, ALIGN_LEFT, note, NO_OUTLINE);
            text_draw("yet", x + 48, y + h * 0.5f + 7, 13, ALIGN_LEFT, note, NO_OUTLINE);
        } else if (compact) {
            text_draw(open ? best : "Locked", x + 48, y + h * 0.5f, 13, ALIGN_LEFT, note, NO_OUTLINE);
        } else {
            const char* name = ci == 0 ? "Grand Prix" : STAGES[ci - 1].name;
            float room = mx - ms * 0.5f - 6 - (x + 53);
            text_draw(name, x + 53, y + 24, minf(15, 15 * room / text_width(name, 15)), ALIGN_LEFT, open ? rgb(30, 36, 50) : rgba(30, 36, 50, 150), NO_OUTLINE);
            text_draw(open ? best : "Locked", x + 53, y + 46, 13, ALIGN_LEFT, note, NO_OUTLINE);
        }
        if (s_save.medal[ci] != MEDAL_NONE) {
            progress_draw_medal((Medal)s_save.medal[ci], mx, my, ms, g.sel_t + ci * 0.3f);
        } else {
            // an empty slot pressed into the plate: dark lip above, light one below
            d2_circle(mx, my + 1, ms * 0.5f, rgb(255, 255, 255));
            d2_circle(mx, my, ms * 0.5f, rgb(128, 142, 164));
            d2_circle(mx, my + 1, ms * 0.42f, rgb(178, 190, 208));
        }
    }
    // detail strip for the hovered stage
    int ci = g.sel_hover >= 0 ? g.sel_hover : 1;
    float sh = compact ? 54 : 38, y = UI_H - UI_SAFE_Y - sh - 4, sy = y + (compact ? 35 : 19);
    d2_skew_rect(sx0, y, sw - 12, sh, 12, rgb(14, 20, 34));
    d2_skew_rect(sx0, y, 6, sh, 12, rgb(41, 182, 236));
    char gp[48];
    snprintf(gp, sizeof gp, "The full race against the clock, %d laps.", gC.laps);
    const char* goal = ci == 0 ? gp : STAGES[ci - 1].goal;
    text_draw(goal, sx0 + 20, sy, compact ? 14 : 16, ALIGN_LEFT, WHITE, NO_OUTLINE);
    if (compact) {
        char head[48];
        if (ci == 0) snprintf(head, sizeof head, "Grand Prix");
        else snprintf(head, sizeof head, "%d  %s", ci, STAGES[ci - 1].name);
        text_font(FONT_DISPLAY);
        text_draw(head, sx0 + 20, y + 16, 18, ALIGN_LEFT, WHITE, NO_OUTLINE);
        text_font(FONT_UI);
    }
    {
        const GlStage* st = ci > 0 ? &STAGES[ci - 1] : NULL;
        int laps = st && st->laps ? st->laps : gC.laps;
        float gold = laps * gC.lap_len / (st ? st->pace[2] : GP_PACE[2]);
        char gb[16], bb[16], line[64];
        gl_format_time(gb, sizeof gb, gold);
        if (s_save.best[ci] > 0) {
            gl_format_time(bb, sizeof bb, s_save.best[ci]);
            snprintf(line, sizeof line, "Gold %s     Best %s", gb, bb);
        } else {
            snprintf(line, sizeof line, "Gold %s", gb);
        }
        text_font(FONT_DISPLAY);
        text_draw(line, sx0 + sw - 14, y + (compact ? 16 : 19), 18, ALIGN_RIGHT, rgb(255, 214, 110), NO_OUTLINE);
        text_font(FONT_UI);
    }
    Pad* p = &g_pad[g.setup.pad[0]];
    if (p->ptr_valid) d2_pointer(p->px, p->py, 0, (p->held & BTN_A) ? 1.0f : 0.0f, 1.0f);
    if (g.sel_press > 0) d2_rect(0, 0, UI_W, UI_H, rgba(8, 12, 22, (u8)(255 * saturate(g.sel_fade))));
}

// ---------------------------------------------------------------- autotest

static bool once(int id) {
    if (id < 0 || id >= 16 || g.shot_done[id]) return false;
    g.shot_done[id] = true;
    return true;
}

static void test_hooks(void) {
    if (!test_active()) return;
    // determinism: everything that shapes the race goes into the run digest every frame
    for (int i = 0; i < g.n; i++) {
        const GlRacer* q = &g.r[i];
        test_digest_f32(q->pos.x); test_digest_f32(q->pos.y); test_digest_f32(q->pos.z);
        test_digest_f32(q->vel.x); test_digest_f32(q->vel.y); test_digest_f32(q->vel.z);
        test_digest_f32(q->yaw); test_digest_f32(q->pitch); test_digest_f32(q->bank); test_digest_f32(q->speed);
        test_digest_f32(q->boost_meter);
        test_digest_u32((unsigned)(q->lap * 64 + q->next_ring));
        test_digest_u32((unsigned)q->finished);
    }
    test_digest_u32(g.rng.s);
    test_digest_u32((unsigned)g.phase);
    static const char* TAG_SHOT[TAG_COUNT] = {NULL, "lm_beach", "lm_pier", "lm_bay", "lm_hill", "lm_plaza", "lm_lighthouse", NULL};
    if (g.phase == PH_INTRO && fabsf(g.t - 1.9f) < DT * 0.5f) test_shot("start_line");
    if (g.phase == PH_RACE && fabsf(g.race_t - 0.6f) < DT * 0.5f) test_shot("go");
    if (g.phase == PH_RACE) {
        const GlView* v = &g.view[0];
        const GlRacer* r = &g.r[v->racer];
        if (!r->finished && r->lap == 0) {
            const GlRing* k = &gC.ring[r->next_ring];
            const char* name = TAG_SHOT[k->tag];
            if (name && v3_dist(r->pos, k->pos) < 24.0f && once(k->tag)) test_shot(name);
        }
        for (int vi = 0; vi < g.nviews; vi++) {
            const GlRacer* q = &g.r[g.view[vi].racer];
            if (q->perfects > 0 && q->perfect_t > 0.2f && q->perfect_t < 0.2f + DT && once(9)) test_shot("perfect");
            if (q->miss_ring >= 0 && q->miss_t > 0.3f && q->miss_t < 0.3f + DT && once(10)) test_shot("missed");
            if (q->draft_t > 0.8f && q->draft_t < 0.8f + DT && once(13)) test_shot("slipstream");
        }
        if (g.nviews >= 2 && fabsf(g.race_t - 14.0f) < DT * 0.5f) test_shot("split");
        if (fabsf(g.race_t - 40.0f) < DT * 0.5f) test_shot("midrace");
        const GlRacer* lead = &g.r[g.order[0]];
        if (lead->lap == gC.laps - 1 && gC.laps > 1 && once(11)) test_shot("final_lap");
        if (g.finished_count > 0 && g.race_t - g.r[g.order[0]].finish_time > 0.35f && once(12)) test_shot("finish");
        for (int i = 0; i < g.n; i++) {
            GlRacer* q = &g.r[i];
            bool ok = isfinite(q->pos.x) && isfinite(q->pos.y) && isfinite(q->pos.z) && isfinite(q->speed) && isfinite(q->yaw) &&
                      isfinite(q->pitch) && isfinite(q->vz) && isfinite(q->bank) && isfinite(q->boost_meter);
            if (!ok) test_expect(false, "racer %d has a non-finite state", i);
            float gnd = gl_ground(q->pos.x, q->pos.z);
            q->below_t = q->pos.y - GL_HANG < gnd - 0.1f ? q->below_t + DT : 0;
            if (q->below_t > 3 * DT) test_expect(false, "racer %d below terrain or water for %.0f frames", i, q->below_t / DT);
            if (q->speed < GL_SPD_MIN - 0.01f || q->speed > GL_SPD_CAP + 0.01f) test_expect(false, "racer %d speed %.2f out of range", i, q->speed);
            if (q->boost_meter < -0.001f || q->boost_meter > 1.001f) test_expect(false, "racer %d boost meter %.3f", i, q->boost_meter);
            // orientation must stay a rotation: unit columns, mutually perpendicular
            Mtx gm, pm;
            gl_glider_mtx(q, gm);
            gl_peb_mtx(q, gm, pm);
            for (int m = 0; m < 2; m++) {
                Mtx* t = m ? &pm : &gm;
                V3 c0 = v3((*t)[0][0], (*t)[1][0], (*t)[2][0]), c1 = v3((*t)[0][1], (*t)[1][1], (*t)[2][1]), c2 = v3((*t)[0][2], (*t)[1][2], (*t)[2][2]);
                float err = fabsf(v3_len(c0) - 1) + fabsf(v3_len(c1) - 1) + fabsf(v3_len(c2) - 1) + fabsf(v3_dot(c0, c1)) + fabsf(v3_dot(c1, c2)) +
                            fabsf(v3_dot(c0, c2));
                if (!(err < 1e-3f)) test_expect(false, "racer %d %s matrix not orthonormal (err %.5f)", i, m ? "pilot" : "glider", err);
            }
            // ring progress only ever moves forward, one ring at a time
            int seq = q->lap * gC.nrings + q->next_ring;
            if (seq < q->ring_seq || seq > q->ring_seq + 1) test_expect(false, "racer %d ring progress jumped %d -> %d", i, q->ring_seq, seq);
            q->ring_seq = seq;
        }
        u32 tris = gfx_tris_last_frame();
        g.tri_sum += tris;
        g.tri_frames++;
        if (tris > g.tri_max) { g.tri_max = tris; g.tri_max_t = g.race_t; }
        // first frame near the triangle budget gets a shot so the heavy view can be reviewed
        static bool s_peak_shot;
        if (g.race_t < DT * 1.5f) s_peak_shot = false;
        if (tris > 57000 && !s_peak_shot) {
            s_peak_shot = true;
            V3 e = g.view[0].camera.eye;
            test_log("glide: near budget %u tris at race_t %.2f, view 0 eye (%.1f %.1f %.1f)", tris, g.race_t, e.x, e.y, e.z);
            test_shot("tri_peak");
        }
    }
    // film=1: a frame-by-frame strip (every 2 frames) of one perfect pass, following the line-perfect ace
    if (test_get_int("film", 0) && g.phase == PH_RACE) {
        static int s_film_skip = -1;
        GlView* fv = &g.view[0];
        if (g.film_state == 0 && g.race_t < DT * 1.5f && g.nhumans == 0) {
            s_film_skip = -1;
            for (int i = 0; i < g.n; i++)
                if (g.r[i].cpu && g.r[i].ai.style == STYLE_ACE) { fv->racer = i; fv->cam.init = false; break; }
        }
        GlRacer* fr = &g.r[fv->racer];
        const GlRing* fk = &gC.ring[fr->next_ring];
        if (g.film_state == 0 && g.race_t > 8.0f && !fr->finished) {
            fr->film_aim = true;
            // start ~0.27 s before the crossing, and only for a gate the pilot is on course to thread dead center
            float vn = v3_dot(fr->vel, fk->n), tp = vn > 1.0f ? -v3_dot(v3_sub(fr->pos, fk->pos), fk->n) / vn : 9.0f;
            int seq = fr->lap * gC.nrings + fr->next_ring;
            if (tp > 0 && tp <= 0.27f && seq != s_film_skip) {
                V3 hit = v3_add(fr->pos, v3_scale(fr->vel, tp));
                hit.y -= 0.45f;
                if (v3_dist(hit, fk->pos) < GL_PERFECT_R * 0.7f) { g.film_state = 1; g.film_t = 0; g.film_ring = fr->next_ring; }
                else s_film_skip = seq;
            }
        } else if (g.film_state == 1) {
            int f = (int)(g.film_t * 60.0f + 0.5f);
            if (fr->last_ring == g.film_ring && fr->pass_t < DT * 1.5f)
                test_log("glide: film pass frame %d (film_%02d), %s", f, f / 2, fr->pass_perfect ? "PERFECT" : "normal");
            if (f % 2 == 0) {
                char nm[24];
                snprintf(nm, sizeof nm, "film_%02d", f / 2);
                test_shot(nm);
            }
            g.film_t += DT;
            if (g.film_t > 0.8f) {
                g.film_state = 2;
                fr->film_aim = false;
                test_log("glide: filmstrip of ring %d, pass %s", g.film_ring, fr->last_ring == g.film_ring && fr->pass_perfect ? "PERFECT" : "normal");
            }
        }
    }
    if (g.phase == PH_END && fabsf(g.end_t - 0.6f) < DT * 0.5f) test_shot("race_end");
}

static void log_summary(void) {
    if (!test_active()) return;
    const GlRacer* a = &g.r[g.order[0]];
    const GlRacer* b = g.n > 1 ? &g.r[g.order[1]] : NULL;
    float gap = -1;
    if (b && a->finished && b->finished) gap = b->finish_time - a->finish_time;
    int best_chain = 0, perfect_total = 0, rings_total = 0;
    static const char* STYLE[STYLE_COUNT] = {"ace", "booster", "drafter"};
    for (int i = 0; i < g.n; i++) {
        const GlRacer* r = &g.r[i];
        best_chain = r->best_chain > best_chain ? r->best_chain : best_chain;
        perfect_total += r->perfects;
        rings_total += r->rings_passed;
        test_log("glide: racer %d %s(%s) finished %d place %d time %.2f progress %.2f rings %d perfects %d best_chain %d misses %d bumps %d stars %d",
                 i, r->cpu ? "cpu" : "human", r->cpu ? STYLE[r->ai.style] : "bot", r->finished, r->finished ? r->finish_place : r->place,
                 r->finished ? r->finish_time : -1.0f, r->progress, r->rings_passed, r->perfects, r->best_chain, r->misses, r->bumps, r->stars);
        test_log("glide: flight %d avg_speed %.1f brake %.1fs boost %.1fs thermal %.1fs", i,
                 r->st_frames > 0 ? r->st_speed / r->st_frames : 0.0f, r->st_brake, r->st_boost, r->st_thermal);
        bool order_ok = r->finished ? r->rings_passed + r->misses == gC.laps * gC.nrings : r->dnf;
        test_expect(order_ok, "racer %d ring accounting: finished %d rings %d of %d dnf %d", i, r->finished, r->rings_passed,
                    gC.laps * gC.nrings, r->dnf);
    }
    test_log("glide: fun overtakes %d lead_changes %d gap_1st_2nd %.2fs best_perfect_chain %d perfect_rate %.2f", g.overtakes,
             g.lead_changes, gap, best_chain, rings_total ? (float)perfect_total / rings_total : 0.0f);
    for (int i = 0; i < g.n; i++)
        if (!g.r[i].cpu)
            test_log("glide: medal human slot %d skill %d racers %d stage %d time %.2f penalty %.2f place %d", i, g.setup.cpu_skill, g.n,
                     g.stage, g.r[i].finished ? g.r[i].finish_time : -1.0f, g.penalty, g.r[i].finished ? g.r[i].finish_place : 0);
    test_log("glide: tris avg %u max %u (at race_t %.1f) over %u frames (%d views)", g.tri_frames ? g.tri_sum / g.tri_frames : 0, g.tri_max,
             g.tri_max_t, g.tri_frames, g.nviews);
}

// ---------------------------------------------------------------- flow

// a trackside spot beside gate k that sees the pilot come in, pass and leave; no spot at all is fine
static bool trackside(const GlRacer* r, const GlRing* k, float side, V3* out) {
    V3 e = v3_add(v3_add(k->pos, v3_scale(k->a, side * (k->radius + 7.0f))), v3_add(v3_scale(k->n, 5.0f), v3(0, 1.5f, 0)));
    e.y = maxf(e.y, gl_ground(e.x, e.z) + 2.0f);
    *out = e;
    float way = gl_wrap_s(k->s - r->ai_s) + 24.0f;
    for (float s = 0; s < way; s += 4.0f) {
        V3 p = gl_line_at(r->ai_s + s);
        if (gl_sight(e, p, 0.9f) < v3_dist(e, p)) return false;
    }
    return true;
}

static void spectator(void) {
    if (g.nhumans > 0) return;
    GlView* v = &g.view[0];
    g.spec_t += DT;
    // filmstrip runs keep the camera on one pilot with no cuts until the strip is captured
    if (test_active() && test_get_int("film", 0) && g.film_state < 2) { v->track_t = 0; return; }
    if (v->track_cd > 0) v->track_cd -= DT;
    if (v->track_t > 0) {
        v->track_t -= DT;
        if (v->track_t <= 0) { v->cam.init = false; v->track_cd = 5.0f; }
    } else if (g.phase == PH_RACE && v->track_cd <= 0 && g.spec_t > 1.5f) {
        const GlRacer* r = &g.r[v->racer];
        const GlRing* k = &gC.ring[r->next_ring];
        float d = v3_dist(r->pos, k->pos);
        if (!r->finished && k->tag != TAG_COAST && d > 26.0f && d < 40.0f) {
            float side = (r->next_ring & 1) ? 1.0f : -1.0f;
            if (trackside(r, k, side, &v->track_eye) || trackside(r, k, -side, &v->track_eye)) v->track_t = 2.3f;
            else v->track_cd = 1.0f;
        }
    }
    int want = v->racer;
    if (g.phase == PH_RACE && g.spec_t > 8.0f) want = (v->racer + 1) % g.n;
    if (g.phase == PH_END || (g.leader_done && g.finished_count == g.n)) want = g.order[0];
    if (want != v->racer && v->track_t <= 0) {
        v->racer = want;
        v->cam.init = false;
        g.spec_t = 0;
        for (int i = 0; i < g.n; i++)
            if (g.r[i].wind_sfx >= 0 && i != want && g.r[want].wind_sfx < 0) { g.r[want].wind_sfx = g.r[i].wind_sfx; g.r[i].wind_sfx = -1; }
    }
}

static bool stage_must_win(void) { return g.st && (g.st->type == ST_DUEL || g.st->type == ST_PACK); }

static void stage_result(void) {
    if (g.stage < 0) return;
    const GlRacer* r = &g.r[0];
    g.medal = 0;
    if (r->finished && !gl_flown_by_hand(r)) {
        test_log("glide: stage %d flown by the autopilot for %.1fs, no medal", g.stage, r->auto_t);
        return;
    }
    if (r->finished) {
        float eff = r->finish_time + g.penalty;
        if (!stage_must_win() || r->finish_place == 1)
            for (int m = 0; m < 3; m++)
                if (gl_centis(eff) <= gl_centis(g.target[m])) g.medal = m + 1;
        if (s_save.best[g.stage] <= 0 || eff < s_save.best[g.stage]) s_save.best[g.stage] = eff;
        if (g.medal > s_save.medal[g.stage]) s_save.medal[g.stage] = (u8)g.medal;
        ladder_store();
        test_log("glide: stage %d result time %.2f penalty %.2f effective %.2f place %d medal %d", g.stage, r->finish_time, g.penalty, eff,
                 r->finish_place, g.medal);
        if (g.medal >= 3) fx_burst(FX_CONFETTI, v3_add(r->pos, v3(0, 3, 0)), gl_fxn(40), 8, WHITE, 0.3f);
    }
}

static void end_race(void) {
    // the summary below is test-only sd logging; keep it out of the frame budget
    if (test_active()) test_exempt_frame();
    g.phase = PH_END;
    g.end_t = 0;
    g.end_race_t = g.race_t;
    for (int i = 0; i < g.n; i++)
        if (!g.r[i].finished) g.r[i].dnf = true;
    sfx_play(SFX_WHISTLE, 0.8f, 1.0f, 0);
    music_finish();
    stage_result();
    log_summary();
}

static bool update_inner(void);
static bool update(void) {
    u64 t0 = gettime();
    s_frame_t0 = t0;
    bool done = update_inner();
    if (s_prof > 0) prof_add(0, t0);
    return done;
}

static bool update_inner(void) {
    g.t += DT;
    if (g.phase == PH_SELECT) {
        select_update();
        return false;
    }
    if (g.crowd_cheer > 0) g.crowd_cheer -= DT;
    g.intro_fade = maxf(0.0f, g.intro_fade - DT / 0.35f);
    float intro_k = 0;
    switch (g.phase) {
        case PH_INTRO:
            gl_hold_step(g.t);
            intro_k = 1.0f - smoothstep(0.5f, GO_T - 0.2f, g.t);
            if (g.t >= GO_T) {
                g.phase = PH_RACE;
                for (int i = 0; i < g.n; i++) {
                    g.r[i].speed = GL_SPD_CRUISE + 4.0f;
                    g.r[i].boost_ring_t = 0.4f;
                }
                sfx_play(SFX_BOOST, 0.7f, 0.9f, 0);
            }
            break;
        case PH_RACE: {
            gl_race_step();
            if (!g.final_lap_music) {
                for (int i = 0; i < g.n; i++)
                    if (g.r[i].lap == gC.laps - 1 && !g.final_lap_music) {
                        g.final_lap_music = true;
                        music_rush(true);
                    }
            }
            bool all = g.finished_count >= g.n;
            bool timeout = g.leader_done && g.race_t - g.leader_done_t >= DNF_AFTER;
            // a solo pilot never waits on rivals once the stage is flown
            if (g.stage >= 0 && g.r[0].finished && g.race_t - g.r[0].finish_time > 2.5f) timeout = true;
            // nobody finishing (everyone lost or idle) still ends the race, with dnfs
            float limit = minf(maxf(gC.laps * gC.lap_len / 8.0f, 150.0f), 280.0f);
            g.time_up = !g.leader_done && g.race_t > limit;
            bool stuck = g.race_t > 300.0f;
            if (stuck) test_expect(false, "race did not finish within 300 s");
            if (all || timeout || stuck || g.time_up) end_race();
            break;
        }
        case PH_END:
            gl_race_step();
            g.end_t += DT;
            // a medal's fanfare lands on the last chord of the music's ending
            if (g.medal > 0 && g.end_t >= 0.88f && g.end_t - DT < 0.88f) sfx_play(SFX_FANFARE, 0.8f, 1, 0);
            if (g.end_t >= END_HOLD + (g.stage >= 0 ? 1.4f : 0.0f)) return true;
            break;
    }
    spectator();
    for (int v = 0; v < g.nviews; v++) gl_cam_update(&g.view[v], intro_k, false);
    test_hooks();
    return false;
}

static void medal_panel(void) {
    if (g.stage < 0 || g.phase != PH_END) return;
    float t = g.end_t - 0.4f;
    if (t < 0) return;
    float in = ease_out_cubic(t / 0.4f);
    float w = 420, h = 120, x = UI_W * 0.5f - w * 0.5f, y = UI_H * 0.58f;
    d2_skew_shadow(x, y + 6, w, h, 18, 0, 14, rgba(0, 8, 24, (u8)(110 * in)));
    d2_skew_rect_grad(x, y, w, h, 18, rgba(28, 38, 58, (u8)(230 * in)), rgba(14, 20, 34, (u8)(230 * in)));
    progress_draw_medal((Medal)g.medal, x + 70, y + h * 0.5f + 8, 64 * in, g.end_t);
    text_font(FONT_DISPLAY);
    static const char* NAMES[4] = {"NO MEDAL", "BRONZE", "SILVER", "GOLD"};
    text_draw(NAMES[g.medal], x + 130, y + 40, 34, ALIGN_LEFT, with_alpha(WHITE, in), NO_OUTLINE);
    char tb[16] = "", gb[16], line[64];
    const GlRacer* r = &g.r[0];
    if (r->finished) gl_format_time(tb, sizeof tb, r->finish_time + g.penalty);
    int next = g.medal < 3 ? g.medal : 2;
    gl_format_time(gb, sizeof gb, g.target[next]);
    text_draw(tb, x + w - 10, y + 40, 30, ALIGN_RIGHT, with_alpha(WHITE, in), NO_OUTLINE);
    text_font(FONT_UI);
    // say what stands between this run and the next medal
    static const char* NEXT[3] = {"Bronze", "Silver", "Gold"};
    if (!r->finished) snprintf(line, sizeof line, "Out of time. %s target %s", NEXT[next], gb);
    else if (!gl_flown_by_hand(r)) snprintf(line, sizeof line, "A CPU flew part of this run.");
    else if (stage_must_win() && r->finish_place != 1) snprintf(line, sizeof line, "Finish first to earn a medal.");
    else snprintf(line, sizeof line, "%s target %s%s", NEXT[next], gb, g.penalty > 0 ? "  \xb7  includes penalties" : "");
    text_draw(line, x + 130, y + 80, 15, ALIGN_LEFT, with_alpha(rgb(190, 204, 224), in), NO_OUTLINE);
}

// pause=<sec>:<len> drives the real pause path mid-boost: the bot holds A, presses + (devrun
// pauses and stops calling update), waits len seconds of paused frames, presses + again
static void pause_bot(void) {
    static int state, frames;
    static float last_t;
    if (!test_active()) return;
    const char* ps = test_get("pause", NULL);
    float at = 0, len = 0;
    if (!ps || sscanf(ps, "%f:%f", &at, &len) != 2 || g.nhumans == 0) return;
    int pad = g.setup.pad[g.view[0].racer];
    const GlRacer* r = &g.r[g.view[0].racer];
    bool frozen = g.t == last_t;
    last_t = g.t;
    switch (state) {
        case 0:
            if (g.phase == PH_RACE && g.race_t >= at && r->boosting) {
                sim_hold(pad, BTN_A | BTN_PLUS);
                test_log("glide: pause requested at race_t %.2f boosting %d meter %.2f", g.race_t, r->boosting, r->boost_meter);
                state = 1;
            }
            break;
        case 1:
            if (frozen) { sim_hold(pad, BTN_A); state = 2; frames = 0; test_shot("paused"); }
            break;
        case 2:
            if (++frames >= (int)(len * 60.0f)) { sim_hold(pad, BTN_A | BTN_PLUS); state = 3; }
            break;
        case 3:
            if (!frozen) {
                test_log("glide: resumed after %d paused frames, boosting %d meter %.2f", frames, r->boosting, r->boost_meter);
                test_expect(g.phase == PH_RACE, "race did not resume after pause");
                state = 4;
            }
            break;
    }
}

static void draw(void) {
    pause_bot();
    if (g.phase == PH_SELECT) {
        select_draw();
        return;
    }
    if (s_prof < 0) s_prof = test_get_int("glide_prof", 0);
    u64 t0 = gettime();
    for (int v = 0; v < g.nviews; v++) gl_draw_view(v);
    if (s_prof) prof_add(1, t0);
    t0 = gettime();
    gfx_viewport_full();
    d2_begin();
    for (int v = 0; v < g.nviews; v++) gl_hud_view(v);
    gl_hud_global();
    if (s_prof) {
        prof_add(2, t0);
        float frame_us = ticks_to_microsecs(gettime() - s_frame_t0);
        if (frame_us > 9000.0f && g.phase != PH_END) test_log("prof spike: %.0fus phase %d race_t %.2f nviews %d", frame_us, g.phase, g.race_t, g.nviews);
        if (++s_prof_n == 300) {
            test_log("prof: update %.0fus  3d %.0fus  hud %.0fus (per frame, %d views)", s_prof_acc[0] / 300, s_prof_acc[1] / 300,
                     s_prof_acc[2] / 300, g.nviews);
            memset(s_prof_acc, 0, sizeof s_prof_acc);
            s_prof_n = 0;
        }
    }
    medal_panel();
    if (g.intro_fade > 0) d2_rect(0, 0, UI_W, UI_H, rgba(8, 12, 22, (u8)(255 * g.intro_fade)));
}

static void results(MatchResult* out) {
    memset(out, 0, sizeof *out);
    snprintf(out->stat_name, sizeof out->stat_name, "Time");
    int best = -1;
    int count = g.setup.count < g.n ? g.setup.count : g.n;
    for (int i = 0; i < count; i++) {
        const GlRacer* r = &g.r[i];
        if (r->finished) {
            float t = r->finish_time + (i == 0 && g.stage >= 0 ? g.penalty : 0);
            int ms = (int)(t * 1000.0f + 0.5f);
            // two pilots inside one millisecond still place the way they crossed
            out->score[i] = (1000000 - ms) * MAX_PLAYERS + MAX_PLAYERS - r->finish_place;
            gl_format_time(out->label[i], sizeof out->label[i], t);
            // the record is a full race time; ladder stages keep their own bests
            if (g.stage <= 0 && gl_flown_by_hand(r) && (best < 0 || gl_centis(t) * 10 < best)) best = gl_centis(t) * 10;
        } else {
            out->score[i] = (int)(r->progress * 100.0f) * MAX_PLAYERS + MAX_PLAYERS - r->place;
            snprintf(out->label[i], sizeof out->label[i], "Out of time");
        }
    }
    out->record_score = best >= 0 ? (600000 - best > 1 ? 600000 - best : 1) : -1;
}

static void shutdown(void) {
    size_t heap0 = pi_heap_used();
    for (int i = 0; i < MAX_PLAYERS; i++)
        if (g.r[i].wind_sfx >= 0) { sfx_stop(g.r[i].wind_sfx); g.r[i].wind_sfx = -1; }
    audio_ambience_volume(1.0f);
    audio_ambience(AMB_NONE, false);
    music_set_tempo(1.0f);
    world_set_detail(0);
    gl_render_free();
    gl_course_free();
    if (test_active()) test_log("glide: shutdown heap %u -> %u bytes", (unsigned)heap0, (unsigned)pi_heap_used());
}

// records are 600000 minus the finish in ms, so the medal screens print them back as a time
static void format_score(int score, char* out, int n) {
    int ms = 600000 - score;
    if (score <= 0 || ms < 0) { snprintf(out, n, "No time yet"); return; }
    gl_format_time(out, n, ms * 0.001f);
}

const GameDef game_glide = {
    "glide",
    "Sky Hoops",
    "Ride the sea breeze and thread every hoop around the isle.",
    {"[PTR] Point to steer", "[A] Boost", "[B] Air brake"},
    {58, 209, 128, 255},
    MUS_GLIDE,
    1,
    4,
    init,
    update,
    draw,
    results,
    shutdown,
    gl_draw_icon,
    format_score,
    .record_name = "Best time",
    .goal = "First across the line wins. Every hoop gives you a push.",
    .goal_solo = "Pick a stage and beat its times for a medal.",
};
