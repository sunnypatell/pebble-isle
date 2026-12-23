// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_AUDIO_SCORE_H
#define PI_AUDIO_SCORE_H

// song source format, compiled to flat event lists at init by audio_seq.c.
//
// a song is an ordered list of sections; each section has a chord chart and one
// track string per part. track strings start with a generator prefix:
//   m:  mml melody     o4 l8 c d e- f+ g4. r8 >c< (ceg)2 [..]2 v100 q7 |
//   d:  drum grid      @16 k:x...x... s:....x... ^y:X !s:..xxXXXX  (^ first bar only, ! last bar only)
//   b:  bass degrees   @8 1.5.8.5b   (1 3 5 7 8 6 2 4 x=ghost b/u/a approach - tie . rest)
//   s:  strum          @8 d.du.udu   (D d U u x=chuck . ring - mute)
//   p:  pad / stabs    (empty = sustain each chord) or @8 X...x...
//   a:  arpeggio       @16 0123 2101 (digits index chord tones upward)
// a song may name two more sections, outside the order. its count-in: two bars at 120 bpm (two beats
// to each count) that end where the theme lands; the countdown covers the last six beats. and its
// ending, a cadence that starts the moment a match is over and rings out. both play every part.
// generator strings may start with vNN to scale velocities by NN/100.
// chords: "F^7 Dm7 | Gm7 C7 | ..." one or more per bar split evenly, "." repeats the previous.

#include "audio_engine.h"

typedef struct {
    uint8_t patch;
    float vol, pan, rev, dly;
    uint8_t mono;
    float glide;
    uint8_t lo, hi;       // register for generated parts (midi)
    uint8_t lint;         // check melody notes against the chords (tools only)
    uint8_t layer;        // 0 always, 1 intensity stem (music_set_layer), 2 calm-only
    const char* all;      // the track of every section that writes none, count-in and ending aside
} PartDef;

typedef struct {
    const char* name;
    int bars;
    const char* chords;
    const char* trk[AUD_MAX_PARTS];
} SecDef;

typedef struct {
    const char* name;
    const char* key;         // the tonic, as a chord: "Em", "Bb"
    float bpm;
    float swing8, swing16;   // 0 straight .. 1 full triplet
    float gain;
    float delay_beats;
    float rev_size;
    int nparts;
    PartDef part[AUD_MAX_PARTS];
    const SecDef* secs;
    int nsecs;
    int order[48];           // section indices, terminated by -1
    int loop_from;           // index into order where the loop starts
    uint32_t seed;
    uint8_t reenter;         // after its first play the track enters at loop_from (skips a quiet intro)
    uint8_t beat_lead;       // 1 + the drum part whose hits are exported as the beat map (0 = none)
    uint8_t count, end;      // 1 + the count-in and the ending section (0 = none)
} SongDef;

AudSong* aud_compile(const SongDef* def);
extern void (*g_aud_log)(const char* fmt, ...);   // tools hook, null on the wii

#endif
