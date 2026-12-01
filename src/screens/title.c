// placeholder title: replaced by the menus/flow work
#include "../core/app.h"
#include "../core/devrun.h"
#include "../core/draw2d.h"
#include "../core/input.h"
#include "../core/test.h"
#include "../core/world.h"

static int s_sel;

static void update(void) {
    if (g_pad[0].down & BTN_DOWN) s_sel = (s_sel + 1) % g_game_count;
    if (g_pad[0].down & BTN_UP) s_sel = (s_sel + g_game_count - 1) % g_game_count;
    if (g_pad[0].down & BTN_A) {
        static MatchSetup s;
        devrun_default_setup(&s, 4, 1);
        devrun_start(g_games[s_sel], &s);
    }
    if (test_active() && app_scene_time() > 1) { test_shot("title_placeholder"); test_finish(true, NULL); }
}

static void draw(void) {
    Camera c;
    world_orbit_camera(&c, v3(0, 1, 0), 30, 10, app_time() * 0.1f);
    gfx_camera(&c);
    world_draw_sky();
    world_draw_island();
    world_draw_sea(0);
    d2_begin();
    text_draw_shadowed("Pebble Isle", UI_W * 0.5f, 110, 84, ALIGN_CENTER, rgb(255, 214, 64), rgb(220, 80, 40));
    for (int i = 0; i < g_game_count; i++)
        text_draw(g_games[i]->title, UI_W * 0.5f, 220 + i * 44, i == s_sel ? 36 : 30, ALIGN_CENTER,
                  i == s_sel ? WHITE : rgba(255, 255, 255, 170), rgb(40, 60, 140));
}

const Scene scene_title = {"title", NULL, update, draw, NULL};
