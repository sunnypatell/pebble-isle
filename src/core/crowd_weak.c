// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// fallbacks for crowd.h; the character system overrides these with strong definitions
#include "crowd.h"
#include "gfx.h"

#define FALLBACK_CAST 48

__attribute__((weak)) void peb_draw_lod(const Peb* p, const PebPose* pose, Mtx world, int lod) {
    peb_draw(p, pose, world);
}

__attribute__((weak)) int peb_lod_for(V3 pos) {
    const Camera* c = gfx_current_camera();
    float d = v3_dist(pos, c->eye);
    return d < 8 ? 0 : d < 22 ? 1 : 2;
}

__attribute__((weak)) int peb_sample_count(void) { return FALLBACK_CAST; }

__attribute__((weak)) const Peb* peb_sample(int i) {
    static Peb cast[FALLBACK_CAST];
    static bool ready;
    if (!ready) {
        for (int k = 0; k < FALLBACK_CAST; k++) peb_random(&cast[k], 5000 + k * 31);
        ready = true;
    }
    return &cast[((i % FALLBACK_CAST) + FALLBACK_CAST) % FALLBACK_CAST];
}
