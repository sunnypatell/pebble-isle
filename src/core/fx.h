// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_FX_H
#define PI_FX_H

#include "gfx.h"

// pooled 3d particles drawn as soft billboards. fx_update runs in the app loop;
// call fx_draw during your 3d pass (after opaque geometry).
typedef enum {
    FX_PUFF,      // soft dust/smoke cloud that grows and fades
    FX_SPARK,     // bright fast streak with gravity
    FX_CONFETTI,  // fluttering spinning paper
    FX_DROP,      // liquid blob with gravity (paint, water)
    FX_STAR,      // twinkling star that pops and spins
    FX_SPLASH,    // white-blue water droplet
    FX_RING,      // expanding flat shockwave ring on the ground
} FxKind;

void fx_init(void);
void fx_clear(void);
void fx_spawn(FxKind k, V3 pos, V3 vel, GXColor c, float size, float life);
// n particles spraying out in a sphere (or upward hemisphere for drops/splash/confetti)
void fx_burst(FxKind k, V3 pos, int n, float speed, GXColor c, float size);
void fx_update(void);
void fx_draw(void);
extern Texture g_tex_star;

#endif
