// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_APP_H
#define PI_APP_H

#include "common.h"

typedef struct Scene {
    const char* name;
    void (*enter)(void);
    void (*update)(void);           // fixed 1/60 s step
    void (*draw)(void);
    void (*leave)(void);
} Scene;

void  app_start(const Scene* first);   // main loop; never returns
void  app_goto(const Scene* s);        // fade out, switch, fade in
void  app_goto_instant(const Scene* s);
const Scene* app_scene(void);
bool  app_transitioning(void);
float app_time(void);                  // seconds since boot (fixed step)
u32   app_steps(void);                 // the same in steps; a late or 50 hz picture can hold two
float app_scene_time(void);            // seconds since the current scene was entered
void  app_quit(void);                  // fade out, then back to the homebrew channel / loader
void  app_mark_ready(void);            // boot: engine systems are loaded (enables world/fx updates)

#endif
