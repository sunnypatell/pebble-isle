// placeholder peb studio (character creator): replaced by the pebs work
#include "../core/app.h"
#include "../core/draw2d.h"
#include "../core/test.h"
#include "studio.h"

static void draw(void) {
    gfx_clear_color(rgb(250, 220, 180));
    d2_begin();
    text_draw("Peb Studio", UI_W * 0.5f, 60, 48, ALIGN_CENTER, WHITE, rgb(200, 90, 60));
    if (test_active() && app_scene_time() > 0.5f) { test_shot("studio_placeholder"); test_finish(true, NULL); }
}

const Scene scene_studio = {"studio", NULL, NULL, draw, NULL};

void studio_open(int index, const Scene* return_to) { app_goto(&scene_studio); }
