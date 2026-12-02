// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_AUDIO_BACKEND_H
#define PI_AUDIO_BACKEND_H

// wii streaming backend internals, exposed for tools/audio/wii_test.c only.
// the game never needs this header; audio.h is the contract.

#include <stdint.h>

typedef struct {
    uint32_t buffers_rendered;
    uint32_t callbacks;
    uint32_t underruns;           // asnd asked for audio and no buffer was ready
    uint64_t render_ticks_last;   // timebase ticks spent in the last aud_render()
    uint64_t render_ticks_max;
    uint64_t render_ticks_total;
    uint64_t init_ticks;          // audio_init() wall time
    int thread_prio;
} AudioBackendStats;

void audio_backend_stats(AudioBackendStats* out);
// called on the audio thread right before buffer n is rendered (deterministic tests)
void audio_backend_set_hook(void (*hook)(uint32_t n, uint64_t last_render_ticks));

#endif
