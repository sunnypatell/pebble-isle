// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_AUDIO_H
#define PI_AUDIO_H

// every sound and song is synthesized at runtime; there are no sample files

typedef enum {
    // ui
    SFX_UI_MOVE, SFX_UI_SELECT, SFX_UI_BACK, SFX_UI_ERROR, SFX_UI_TOGGLE,
    // match flow
    SFX_COUNT_BEEP, SFX_COUNT_GO, SFX_WHISTLE, SFX_TICK, SFX_TIMEUP,
    SFX_FANFARE, SFX_SPARKLE, SFX_CHEER, SFX_AWW,
    // action
    SFX_POP, SFX_SPLAT, SFX_THROW, SFX_HIT, SFX_BOING, SFX_SPLASH, SFX_DASH,
    SFX_BUMP, SFX_COIN, SFX_COMBO, SFX_RING, SFX_BOOST, SFX_FALL, SFX_STEP,
    SFX_JUMP, SFX_LAND, SFX_BREAK, SFX_WIND,
    // peb voices, pitch varies per character
    SFX_VOICE_YAY, SFX_VOICE_OOF, SFX_VOICE_HUH, SFX_VOICE_HMM,
    SFX_COUNT
} SfxId;

typedef enum {
    MUS_NONE = -1,
    MUS_TITLE, MUS_MENU, MUS_PAINT, MUS_BUMPER, MUS_TOSS, MUS_GLIDE,
    MUS_RESULTS, MUS_FINALE,
    MUS_COUNT
} MusicId;

void audio_init(void);
void audio_update(void);                 // once per frame on the main thread

// vol 0..1, pitch 1 = original, pan -1 (left) .. 1 (right). returns a handle or -1
int  sfx_play(SfxId id, float vol, float pitch, float pan);
void sfx_stop(int handle);
// looping sounds (wind, engines). keep the handle and update every frame
int  sfx_loop(SfxId id, float vol, float pitch);
void sfx_loop_set(int handle, float vol, float pitch, float pan);

void music_play(MusicId id);             // crossfades from the current track
void music_stop(float fade_seconds);
void music_set_tempo(float scale);       // 1 = normal; games speed up near the end
MusicId music_current(void);

void audio_set_volume(float music, float sfx);

#endif
