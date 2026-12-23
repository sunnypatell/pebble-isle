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
    // ---- v2, appended. zero is neutral everywhere, so v1 records read exactly as before
    u8 face;          // face shape (PEB_FACES)
    u8 nose;          // nose style (PEB_NOSES)
    u8 facial_hair;   // 0 = from the extra bits, else a PEB_FACIAL_HAIRS style
    u8 glasses;       // 0 = from the extra bit, else a PEB_GLASSES style
    u8 eye_color;     // PEB_EYE_COLORS, 0 = brown
    s8 eye_size, eye_y, eye_gap, eye_tilt;       // placement steps, PEB_ADJ_MIN..PEB_ADJ_MAX
    s8 brow_size, brow_y, brow_gap, brow_tilt;
    s8 nose_size, nose_y;
    s8 mouth_size, mouth_y;
    u8 flags;         // PEB_FLAG_*
} Peb;

// counts of each option, for creators and randomizers
enum { PEB_SKINS = 8, PEB_OUTFITS = 13, PEB_BODIES = 4, PEB_EYES = 16, PEB_BROWS = 12,
       PEB_MOUTHS = 12, PEB_HAIRS = 24, PEB_HAIR_COLORS = 10, PEB_HATS = 10 };
#define PEB_EXTRA_BLUSH    1
#define PEB_EXTRA_FRECKLES 2
#define PEB_EXTRA_GLASSES  4

typedef enum {
    PEB_IDLE, PEB_WALK, PEB_RUN, PEB_JUMP, PEB_FALL, PEB_THROW, PEB_CHEER, PEB_SAD,
    PEB_DIZZY, PEB_SIT, PEB_GLIDE, PEB_WAVE, PEB_PUSH, PEB_SWIM, PEB_CELEBRATE,
    PEB_BOWL,         // underarm: charge swings the arm back, the release swings it through low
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
    float   charge;       // 0..1 wind-up for PEB_THROW / PEB_BOWL (1 = fully drawn back); <0 = release follow-through
    float   look_x, look_y; // eye direction -1..1
    GXColor paint;        // overlay tint (paint splats etc.), alpha = strength
    // optional hand placement over the animation (a drumhead, a rail, a tiller), in body space:
    // origin at the hips, +y up the spine, +z forward, x < 0 for the right hand. hand_w blends
    // 0..1 from the animated hand to hand_at; zero leaves the animation alone
    V3      hand_at[2];   // [0] right, [1] left
    float   hand_w[2];
    float   seat_h;       // PEB_SIT on a bench or chair: seat height above the ground, body units (0: on the ground)
} PebPose;

void pebs_init(void);
void peb_default(Peb* p);
void peb_random(Peb* p, u32 seed);
void pose_reset(PebPose* pose);

// feet at the origin of world, facing +z. an average peb is ~1.0 unit tall.
void  peb_draw(const Peb* p, const PebPose* pose, Mtx world);
float peb_height(const Peb* p);
static inline float peb_voice(const Peb* p) { return 1.22f - p->height / 255.0f * 0.4f; }   // pitch: small ones speak higher
float peb_hip_height(const Peb* p);   // the origin of PebPose.hand_at, above the feet
// where a character's hand ([0] right, [1] left) was drawn this frame or the last, in world space,
// for props held in it; near is where the character was drawn. false if it has not been drawn
bool peb_hand_world(const Peb* p, V3 near, int hand, V3* out);
GXColor peb_favorite_color(const Peb* p);
float peb_crown(const Peb* p);        // how far hair or hat reaches above the middle of the head, for framing
// head and shoulders in a ui rect or a circle, with room for tall hair and hats. call during 2d
// drawing; the 3d camera stays as it was
void peb_portrait(const Peb* p, PebFace face, float x, float y, float w, float h, float t);
void peb_portrait_round(const Peb* p, PebFace face, float cx, float cy, float r, float t);

// random cpu names
const char* peb_random_name(u32 seed, const Peb* p);

#endif

// ---- appended: grown-up face extras (bits 3..6 of Peb.extra)
#define PEB_EXTRA_MUSTACHE 8
#define PEB_EXTRA_BEARD    16
#define PEB_EXTRA_STUBBLE  32
#define PEB_EXTRA_LINES    64   // age lines

#ifndef PI_PEBS_V2_H
#define PI_PEBS_V2_H
// ---- appended: peb v2 option counts, placement range and flags
enum { PEB_FACES = 4, PEB_NOSES = 8, PEB_FACIAL_HAIRS = 8, PEB_GLASSES = 6, PEB_EYE_COLORS = 8 };
#define PEB_ADJ_MIN (-8)
#define PEB_ADJ_MAX 8
#define PEB_FLAG_HAIR_FLIP 1
#define PEB_FLAG_EARRINGS  2
#define PEB_FLAG_MOLE      4
#define PEB_FLAG_LIP_SHIFT 3            // bits 3..4: lip tint, 0 = natural
#define PEB_FLAG_LIP_MASK  (3 << PEB_FLAG_LIP_SHIFT)
// clamps every field into range and terminates the name (save_load calls it on every record)
void peb_sanitize(Peb* p);
// boot in slices: a few milliseconds of work per call, true once characters are ready
// (pebs_init loops over it)
bool pebs_init_step(void);
// guests for cpu players and crowds: the console's own miis first, then the sample cast.
// the first call reads the mii database, so make it during loading
int peb_guest_count(void);
const Peb* peb_guest(int i);
// the console owner's own peb (the default first roster slot on a fresh save)
const Peb* peb_owner(void);

extern const GXColor PEB_HAIR_RGB[PEB_HAIR_COLORS];

#endif
