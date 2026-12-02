// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_PEBS_H
#define PI_PEBS_H

#include "common.h"

// a peb is a tiny template record (like a mii): every character is built at
// draw time from shared part meshes picked and colored by these fields.
typedef struct {
    char name[11];
    u8 skin;          // skin palette index
    u8 outfit;        // outfit color index (also the peb's favorite color)
    u8 body;          // body shape variant
    u8 eyes;          // eye style
    u8 brows;         // brow style
    u8 mouth;         // resting mouth style
    u8 hair;          // hair style, 0 = none
    u8 hair_color;
    u8 hat;           // accessory, 0 = none
    u8 height;        // 0..255, 128 = average
    u8 width;         // 0..255, 128 = average
    u8 extra;         // cheeks / freckles / glasses flags
} Peb;

// counts of each option, for creators and randomizers
enum { PEB_SKINS = 8, PEB_OUTFITS = 12, PEB_BODIES = 3, PEB_EYES = 8, PEB_BROWS = 5,
       PEB_MOUTHS = 6, PEB_HAIRS = 10, PEB_HAIR_COLORS = 10, PEB_HATS = 10 };
#define PEB_EXTRA_BLUSH    1
#define PEB_EXTRA_FRECKLES 2
#define PEB_EXTRA_GLASSES  4

typedef enum {
    PEB_IDLE, PEB_WALK, PEB_RUN, PEB_JUMP, PEB_FALL, PEB_THROW, PEB_CHEER, PEB_SAD,
    PEB_DIZZY, PEB_SIT, PEB_GLIDE, PEB_WAVE, PEB_PUSH, PEB_SWIM, PEB_CELEBRATE,
    PEB_ANIM_COUNT
} PebAnim;

typedef enum {
    FACE_AUTO,        // resting face with automatic blinking
    FACE_HAPPY, FACE_GRIN, FACE_SURPRISED, FACE_SAD, FACE_DETERMINED, FACE_DIZZY,
    FACE_SLEEPY, FACE_WINK, FACE_SHOUT,
    FACE_COUNT
} PebFace;

typedef struct {
    PebAnim anim;
    float   t;            // seconds into the current anim; the caller advances it
    float   speed;        // locomotion speed in units/s, drives the walk/run cadence
    PebFace face;
    float   squash;       // >0 stretch, <0 squash; decays on the caller's side
    float   lean;         // extra forward lean, radians
    float   charge;       // 0..1 wind-up for PEB_THROW (1 = fully drawn back); <0 = release follow-through
    float   look_x, look_y; // eye direction -1..1
    GXColor paint;        // overlay tint (paint splats etc.), alpha = strength
} PebPose;

void pebs_init(void);
void peb_default(Peb* p);
void peb_random(Peb* p, u32 seed);
void pose_reset(PebPose* pose);

// feet at the origin of world, facing +z. an average peb is ~1.0 unit tall.
void  peb_draw(const Peb* p, const PebPose* pose, Mtx world);
float peb_height(const Peb* p);
GXColor peb_favorite_color(const Peb* p);
// head-and-shoulders portrait in a ui rect (uses gfx_inset; call during 2d drawing)
void peb_portrait(const Peb* p, PebFace face, float x, float y, float w, float h, float t);

// random cpu names
const char* peb_random_name(u32 seed);

#endif
