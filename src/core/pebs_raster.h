// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_PEBS_RASTER_H
#define PI_PEBS_RASTER_H

// portable cpu rasterizer for peb faces: signed distance shapes with analytic
// antialiasing. no libogc dependencies so it also builds on a pc for art iteration.

#include <stdbool.h>
#include <stdint.h>

typedef struct { uint8_t r, g, b, a; } FrColor;

// face texture span: yaw +-FR_YAW_SPAN, pitch +-FR_PITCH_SPAN (radians) around the head front.
// face units: x = yaw * cos(pitch), y = pitch (about one head radius per unit)
#define FR_YAW_SPAN   0.977f
#define FR_PITCH_SPAN 0.733f

// expression ids mirror PebFace
enum { FR_AUTO, FR_HAPPY, FR_GRIN, FR_SURPRISED, FR_SAD, FR_DETERMINED, FR_DIZZY, FR_SLEEPY,
       FR_WINK, FR_SHOUT, FR_FACE_COUNT };
enum { FR_EYE_STYLES = 16, FR_BROW_STYLES = 12, FR_MOUTH_STYLES = 12 };
#define FR_BLUSH    1
#define FR_FRECKLES 2
#define FR_GLASSES  4
#define FR_MUSTACHE 8
#define FR_BEARD    16
#define FR_STUBBLE  32
#define FR_LINES    64
#define FR_MOLE_BIT 8     // with FR_MUSTACHE gone from specs, its bit marks a mole

typedef struct {
    uint8_t eyes, brows, mouth, extra, face;
    uint8_t nose;           // nose style 0..7 (6 and 7 are drawn, the rest add a soft hint)
    uint8_t blink;          // eyes shut for a blink
    uint8_t bake_pupils;    // paint pupils into the texture (small lods, icons)
    float   look_x, look_y; // baked gaze -1..1 (only with bake_pupils)
    FrColor brow;           // brow color (from hair color)
} FaceSpec;

typedef struct {
    int w, h;
    uint8_t* rgba;          // premultiplied rgba, w*h*4
    uint8_t* mask;          // optional w*h coverage of "pupil may show here"
    bool planar;            // false: equirect head mapping, true: window x0..x1, y0..y1
    float x0, y0, x1, y1;   // planar window in face units (y up)
    FrColor bg;             // starting fill (alpha 0 for face textures)
    float bold;             // min stroke half-width in texels (thin lines survive small sizes)
    uint8_t* occ;           // optional (w/16)*(h/16) grid of touched 16x16 cells
    bool occ_valid;         // occ describes everything non-clear in rgba/mask (enables partial clears)
} FaceTarget;
#define FR_CELL 16

void fr_clear(FaceTarget* t);
void fr_face(const FaceSpec* f, FaceTarget* t);
// the same work in pieces, for spreading a big raster over several frames
#define FR_FACE_STEPS 6
void fr_face_step(const FaceSpec* f, FaceTarget* t, int step);
// one feature group only (studio icons): 0 eyes, 1 brows, 2 mouth
void fr_part(int kind, const FaceSpec* f, FaceTarget* t);
// pupil drawn at the window center with transparent surroundings (gaze tiles)
void fr_pupil(int eye_style, FaceTarget* t, float cx, float cy);

// ---- sprites: single features rendered once at boot, composited on the gpu (pebs_face.c)
typedef struct {
    float ex, ey, rx, ry;   // eye center (left, +x) and opening radii
    float prx, pry;         // pupil / iris radii
    float mrx, mry;         // dot styles: the region the dot roams
    float range_x, range_y; // how far a pupil may wander
    int kind;               // pupil look
    bool white;
} FrEyeMetrics;
#define FR_PUPIL_RX 0.08f
#define FR_PUPIL_RY 0.09f
#define FR_MOUTH_Y (-0.53f)
enum { FR_X_CHEEKS, FR_X_LINES, FR_X_NOSE, FR_X_MOLE };
void fr_eye_metrics(int style, FrEyeMetrics* m);
// the +x eye of f in its state; ink_only skips the white so rgba alpha is the ink, otherwise
// the mask holds where the pupil may show
void fr_eye_one(const FaceSpec* f, bool ink_only, FaceTarget* t);
void fr_brow_one(const FaceSpec* f, FaceTarget* t);
void fr_brow_center(int eye_style, float* x, float* y);
void fr_brow_pose(int face, int side, float* dy, float* rot, float* arch);
// iris + pupil + glint at the window center at FR_PUPIL_RX/RY
void fr_pupil_col(int kind, FrColor hi, FrColor lo, FaceTarget* t);
void fr_extra(int kind, const FaceSpec* f, FaceTarget* t);
// facial hair as density maps over head angles: coverage in alpha, premultiplied strand tone in
// rgb. kinds match FHS_* in pebs_internal.h, then stubble; lip picks the part above the mouth
enum { FR_FH_STACHE, FR_FH_BEARD, FR_FH_SHORT, FR_FH_GOATEE, FR_FH_CHIN, FR_FH_STRAP, FR_FH_STUBBLE, FR_FH_COUNT };
void fr_fhair(int kind, bool lip, int w, int h, float yaw, float top, float bottom, uint8_t* rgba);

typedef struct {
    float ex, ey;           // right eye center is (-ex, ey), left (+ex, ey)
    float range_x, range_y; // how far a pupil may wander inside the eye
    bool  open[2];          // which eyes show pupils for this face state
} FrEyeInfo;
void fr_eye_info(const FaceSpec* f, FrEyeInfo* out);
// horizontal tile period for gaze tiles (distance between the eyes)
float fr_eye_period(int eye_style);

#endif
