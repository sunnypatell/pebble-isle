// placeholder: replaced by the bumper minigame work
#include "../../core/app.h"
#include "../../core/draw2d.h"
#include "../../core/game.h"
#include "../../core/hud.h"
#include "../../core/test.h"
#include "../../core/world.h"

#include <stdio.h>

static MatchSetup s_setup;
static float s_t;
static PebPose s_pose[MAX_PLAYERS];

static void init(const MatchSetup* s) { s_setup = *s; s_t = 0; for (int i = 0; i < MAX_PLAYERS; i++) pose_reset(&s_pose[i]); }
static bool update(void) {
    s_t += DT;
    for (int i = 0; i < s_setup.count; i++) { s_pose[i].anim = PEB_RUN; s_pose[i].t += DT; s_pose[i].speed = 3; }
    if (test_active() && s_t > 1.0f && s_t <= 1.0f + DT) test_shot("bumper_placeholder");
    return s_t > 4.0f;
}
static void draw(void) {
    Camera c;
    world_orbit_camera(&c, v3(0, 2.4f, 0), 9, 4, 0.4f);
    gfx_camera(&c);
    world_draw_sky();
    world_draw_island();
    for (int i = 0; i < s_setup.count; i++) {
        float a = s_t * 0.8f + i * TAU_F / s_setup.count;
        V3 p = v3(cosf(a) * 2.5f, world_island_height(cosf(a) * 2.5f, sinf(a) * 2.5f), sinf(a) * 2.5f);
        Mtx m;
        mtx_trs(m, p, -a, v3(1, 1, 1));
        gfx_shadow_blob(p, 0.4f, 0.6f);
        peb_draw(&s_setup.peb[i], &s_pose[i], m);
    }
    world_draw_sea(0);
    d2_begin();
    hud_timer(4 - s_t);
    text_draw_shadowed("Bumper Bay", UI_W * 0.5f, 120, 60, ALIGN_CENTER, WHITE, rgb(64, 156, 255));
}
static void results(MatchResult* r) {
    snprintf(r->stat_name, sizeof r->stat_name, "Points");
    for (int i = 0; i < s_setup.count; i++) { r->score[i] = 10 * (i + 1); snprintf(r->label[i], sizeof r->label[i], "%d", r->score[i]); }
    r->record_score = -1;
}
static void shutdown(void) {}
static void icon(float cx, float cy, float size, float t) { d2_circle(cx, cy, size * 0.5f, rgb(64, 156, 255)); }

const GameDef game_bumper = {
    "bumper", "Bumper Bay", "Bonk rivals into the sea!", {"[PTR] Point", "[A] Act", NULL, NULL}, {64, 156, 255, 255}, MUS_BUMPER, 1, 4,
    init, update, draw, results, shutdown, icon};
