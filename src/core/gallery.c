// engine test card: every 2d primitive, text, glyphs, hud pieces, a 3d inset and
// peb portraits on one screen. `mode=gallery` renders it and exits.
#include "app.h"
#include "draw2d.h"
#include "fx.h"
#include "hud.h"
#include "progress.h"
#include "test.h"
#include "world.h"

static void draw(void) {
    float t = app_scene_time();
    Camera c;
    world_orbit_camera(&c, v3(0, 1, 0), 26, 9, 0.6f + t * 0.1f);
    gfx_camera(&c);
    world_draw_sky();
    world_draw_island();
    world_draw_sea(0);
    if ((int)(t * 60) % 20 == 0) fx_burst(FX_CONFETTI, v3(0, 4, 0), 12, 6, WHITE, 0.35f);
    if ((int)(t * 60) % 30 == 0) fx_burst(FX_STAR, v3(-3, 3, 2), 6, 3, rgb(255, 230, 80), 0.6f);
    fx_draw();

    d2_begin();
    d2_shadow(30, 30, 380, 300, 26, 18, rgba(0, 20, 60, 80));
    d2_rrect_grad(30, 30, 380, 300, 26, rgb(255, 255, 255), rgb(225, 234, 250));
    text_draw_shadowed("Pebble Isle", 220, 70, 56, ALIGN_CENTER, rgb(255, 214, 64), rgb(220, 80, 40));
    text_draw("The quick brown fox jumps", 50, 120, 26, ALIGN_LEFT, rgb(50, 60, 90), NO_OUTLINE);
    text_draw("over the lazy dog 0123456789", 50, 150, 20, ALIGN_LEFT, rgb(50, 60, 90), NO_OUTLINE);
    text_draw("Small text stays crisp: 16px", 50, 176, 16, ALIGN_LEFT, rgb(90, 100, 130), NO_OUTLINE);
    for (int g = 0; g < 11; g++) d2_button_glyph(g, 60 + (g % 6) * 56, 220 + (g / 6) * 52, 34);
    d2_ring(350, 270, 30, 10, 0, TAU_F * fmodf(t * 0.3f, 1.0f), rgb(64, 156, 255));
    d2_star(350, 270, 14, t, rgb(255, 196, 41));
    for (int m = 0; m <= MEDAL_PLATINUM; m++) progress_draw_medal((Medal)m, 470 + m * 70, 290, 46, t + m * 0.3f);

    for (int i = 0; i < 4; i++) {
        Peb p;
        peb_random(&p, 11 + i * 13);
        float x = 440 + i * 100, y = 40;
        d2_shadow(x, y + 4, 88, 110, 18, 10, rgba(0, 20, 60, 70));
        d2_rrect(x, y, 88, 110, 18, PLAYER_COLORS[i]);
        peb_portrait(&p, FACE_HAPPY, x + 4, y + 4, 80, 80, t);
        text_draw(p.name, x + 44, y + 96, 18, ALIGN_CENTER, WHITE, NO_OUTLINE);
    }

    hud_timer(83.0f - t * 30);
    hud_countdown(fmodf(t * 1.5f, 4.0f));
    static MatchSetup ms;
    if (!ms.count) {
        ms.count = 4;
        for (int i = 0; i < 4; i++) { ms.human[i] = i == 0; peb_random(&ms.peb[i], 11 + i * 13); }
    }
    const char* labels[4] = {"42%", "18%", "27%", "13%"};
    hud_scores(&ms, labels, 1);
    hud_popup(560, 300, "+10", rgb(255, 230, 80), fmodf(t, 1.1f));
    for (int i = 0; i < 4; i++) d2_pointer(470 + i * 70 + sinf(t * 2 + i) * 10, 200 + cosf(t * 2 + i) * 10, i, i == 1 ? 1 : 0, 1);

    if (test_active()) {
        if (fabsf(t - 0.5f) < DT * 0.5f) test_shot("gallery_a");
        if (fabsf(t - 2.0f) < DT * 0.5f) { test_shot("gallery_b"); }
        if (t > 2.1f) test_finish(true, NULL);
    }
}

const Scene scene_gallery = {"gallery", NULL, NULL, draw, NULL};
