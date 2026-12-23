// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "core/app.h"
#include "core/audio.h"
#include "core/boot.h"
#include "core/devrun.h"
#include "core/fx.h"
#include "core/gfx.h"
#include "core/input.h"
#include "core/pebs.h"
#include "core/save.h"
#include "core/test.h"
#include "core/world.h"

#include <ogc/lwp_watchdog.h>
#include <stdlib.h>

// travels inside every binary so the authorship and terms can't be separated from it
static const char k_copyright[] =
    "Pebble Isle (c) 2026 Sunny Patel. All rights reserved. LicenseRef-PebbleIsle-1.0. "
    "https://github.com/sunnypatell/pebble-isle";

extern const Scene scene_title, scene_studio, scene_gallery, scene_pebs_showcase, scene_world_showcase, scene_mtxstress, scene_texlab,
    scene_savetest;
// test scenes that exist only once their module is in the build
extern const Scene scene_clutter_lab __attribute__((weak));
extern const Scene scene_life_lab __attribute__((weak));
extern const Scene scene_render_lab __attribute__((weak));
extern const Scene scene_miitest;

static const Scene* lab(const Scene* s, const char* name) {
    if (!s) test_finish_now(false, name);
    return s;
}

// libogc keeps this one out of its headers
extern void __exception_setreload(int seconds);

int main(void) {
    // its crash screen waits for a reset button the wii u does not have
    __exception_setreload(15);
    gfx_init();
    test_init();
    // power-on to the nearest tick: no two evenings deal the same party
    if (!test_active()) g_rng.s = (u32)gettime() * 0x9e3779b1u | 1;
    input_init();
    test_log("%s", k_copyright);
    if (test_active()) input_synthetic(true);

    const char* mode = test_get("mode", "");
    const Scene* first = &scene_title;
    MatchSetup setup;
#ifdef ONLY_GAME
    devrun_default_setup(&setup, 4, test_active() ? 0 : 1);
    first = devrun_scene(g_games[0], &setup);
#endif
    if (!strcmp(mode, "game")) {
        const GameDef* g = game_find(test_get("game", ""));
        if (!g) test_finish_now(false, "unknown game id");
        devrun_default_setup(&setup, test_get_int("players", 4), test_get_int("humans", 0));
        setup.cpu_skill = test_get_int("skill", 1);
        setup.variant = test_get_int("variant", 0);
        // promo captures: the owner's own character as player one
        if (test_get_int("owner", 0)) setup.peb[0] = *peb_owner();
        first = devrun_scene(g, &setup);
    } else if (!strcmp(mode, "texlab")) {
        first = &scene_texlab;
    } else if (!strcmp(mode, "mtxstress")) {
        first = &scene_mtxstress;
    } else if (!strcmp(mode, "gallery")) {
        first = &scene_gallery;
    } else if (!strcmp(mode, "pebs")) {
        first = &scene_pebs_showcase;
    } else if (!strcmp(mode, "world")) {
        first = &scene_world_showcase;
    } else if (!strcmp(mode, "studio")) {
        first = &scene_studio;
    } else if (!strcmp(mode, "savetest")) {
        first = &scene_savetest;
    } else if (!strcmp(mode, "miitest")) {
        first = &scene_miitest;
    } else if (!strcmp(mode, "clutter")) {
        first = lab(&scene_clutter_lab, "mode=clutter is not in this build");
    } else if (!strcmp(mode, "life")) {
        first = lab(&scene_life_lab, "mode=life is not in this build");
    } else if (!strcmp(mode, "render")) {
        first = lab(&scene_render_lab, "mode=render is not in this build");
    }
    boot_start(first);
    return 0;
}
