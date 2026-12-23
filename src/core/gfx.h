// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_GFX_H
#define PI_GFX_H

#include "common.h"

// ui space is UI_W x UI_H virtual pixels with (0,0) top-left. UI_W is 854 on a
// 16:9 wii and 640 on 4:3; the efb is always 640 wide (anamorphic on 16:9)
#define UI_H 480.0f
extern float UI_W;
// title-safe margins: tvs crop the picture edge, so text, scores, buttons and icons stay inside
// x in [UI_SAFE_X, UI_W - UI_SAFE_X] and y in [UI_SAFE_Y, UI_H - UI_SAFE_Y]
#define UI_SAFE_X 32.0f
#define UI_SAFE_Y 24.0f
extern GXRModeObj* g_rmode;
bool gfx_widescreen(void);
int  gfx_refresh_hz(void);           // 60, or 50 on a pal console set to 50 hz
u32  gfx_refreshes(void);            // counts on in real time, also while a frame is late

void gfx_init(void);
void gfx_frame_begin(void);
void gfx_frame_end(void);
// a mark in the draw stream: wait on it before rewriting vertices an earlier view may still be drawing
u16  gfx_fence(void);
void gfx_fence_wait(u16 fence);
void gfx_clear_color(GXColor c);     // background for the next frame

// ---- 3d ----
typedef struct {
    V3 eye, target, up;
    float fovy;                      // degrees
    float znear, zfar;
} Camera;

void gfx_viewport(float x, float y, float w, float h);   // ui units, for split screen
void gfx_backdrop(bool on);      // while on, everything lands behind whatever is already there
void gfx_viewport_full(void);
void gfx_viewport_get(float* x, float* y, float* w, float* h);   // current viewport, ui units
void gfx_camera(const Camera* cam);  // aspect comes from the current viewport
void gfx_steady(bool on);            // the options toggle
float gfx_sway(void);                // 1, or 0 for a steady camera: scales every shake, roll and rush of zoom
const Camera* gfx_current_camera(void);
void gfx_view_mtx(Mtx out);
// world -> ui coords inside the current viewport; false when behind the camera
bool gfx_project(V3 world, float* ux, float* uy);
// false when a sphere in model space is certainly out of the current view. gfx_draw* ask this for every
// mesh themselves; ask it before working out something big made of many
bool gfx_sees(Mtx model, V3 center, float radius);
// ui coords -> world ray through the current camera/viewport (dir is normalized)
void gfx_unproject(float ux, float uy, V3* origin, V3* dir);
// ui coords -> point on the horizontal plane y = plane_y; false if the ray misses it
bool gfx_pick_plane(float ux, float uy, float plane_y, V3* hit);

// sunlight: dir is the direction light travels, in world space
void gfx_sun(V3 dir, GXColor color, GXColor ambient);
void gfx_sun_get(V3* dir, GXColor* color, GXColor* ambient);   // what the world (or a game) last set; NULLs skipped
void gfx_fog(GXColor color, float start, float end);
void gfx_fog_off(void);
// toon ramp: shadow tint, lit tint and the softness of the terminator (0.02..0.3)
void gfx_toon_ramp(GXColor shadow, GXColor lit, float softness);

typedef enum { BLEND_OFF, BLEND_ALPHA, BLEND_ADD, BLEND_MUL } BlendMode;
void gfx_blend(BlendMode m);
void gfx_depth(bool test, bool write);
void gfx_cull(u8 mode);              // GX_CULL_BACK (default), GX_CULL_FRONT, GX_CULL_NONE

// matrices (Mtx is libogc's 3x4 row-major)
void mtx_identity(Mtx m);
void mtx_trs(Mtx out, V3 pos, float yaw, V3 scale);          // T * Ry * S
// T * S * (Ry * Rx * Rz): the scale acts along the PARENT's axes, after the rotation. fine for
// uniform scale or no rotation; with both, the part comes out sheared. existing art is tuned to it
void mtx_trs_euler(Mtx out, V3 pos, V3 rot, V3 scale);
// T * (Ry * Rx * Rz) * S: sizes the part along its own axes, then rotates it. use this for new work
void mtx_trs_local(Mtx out, V3 pos, V3 rot, V3 scale);
void mtx_mul(Mtx out, Mtx a, Mtx b);                         // out = a * b
V3   mtx_apply(Mtx m, V3 p);
V3   mtx_apply_dir(Mtx m, V3 d);

// ---- meshes ----
typedef struct Mesh {
    void* dl; u32 dl_size;
    f32* pos; f32* nrm; u8* clr; f32* uv;
    u16 nverts; u32 ntris;
    bool has_uv, compact;            // compact: packed attributes, see mesh_compact()
    V3 center; float radius;         // bounding sphere in model space; radius 0 = vertices move, always drawn
} Mesh;

#define MB_FLAT 1                    // faceted low-poly look (per-face normals)

void  mb_begin(int flags);
u16   mb_vert(V3 p, V3 n, GXColor c);
u16   mb_vert_uv(V3 p, V3 n, GXColor c, float u, float v);
void  mb_tri(u16 a, u16 b, u16 c);
void  mb_quad(u16 a, u16 b, u16 c, u16 d);   // counter-clockwise when viewed from the front
u16   mb_count(void);
Mesh* mb_end(void);
void  mesh_free(Mesh* m);

// shape generators append to the current builder, transformed by xf (NULL = identity)
void mb_sphere(Mtx xf, int seg_u, int seg_v, GXColor c);            // radius 1
void mb_hemisphere(Mtx xf, int seg_u, int seg_v, GXColor c);        // y >= 0 half, open bottom
void mb_box(Mtx xf, GXColor c);                                     // unit cube centered on origin
void mb_rounded_box(Mtx xf, V3 size, float r, int seg, GXColor c);  // size = full extents
void mb_cylinder(Mtx xf, int seg, bool caps, GXColor c);            // radius 1, y 0..1
void mb_cone(Mtx xf, int seg, bool cap, GXColor c);                 // radius 1 at y 0, apex y 1
void mb_capsule(Mtx xf, float r, float h, int seg, GXColor c);      // y 0..h+2r, radius r
void mb_torus(Mtx xf, float R, float r, int seg_u, int seg_v, GXColor c);
void mb_disc(Mtx xf, int seg, GXColor c);                           // y-up, radius 1
void mb_plane(Mtx xf, int nx, int nz, GXColor c);                   // y-up, -0.5..0.5, with uv 0..1

// ---- drawing ----
void gfx_draw(const Mesh* m, Mtx model, GXColor tint);                     // toon shaded
void gfx_draw_soft(const Mesh* m, Mtx model, GXColor tint);                // smooth lambert
void gfx_draw_unlit(const Mesh* m, Mtx model, GXColor tint);
// depth alone, ahead of something big and opaque that is drawn last: nothing behind it gets shaded meanwhile
void gfx_draw_depth(const Mesh* m, Mtx model);
typedef struct Texture Texture;
void gfx_draw_tex(const Mesh* m, Mtx model, const Texture* t, GXColor tint, bool lit);
// base texture times a faster-repeating detail texture (x2, mid-grey = neutral), e.g. terrain
void gfx_draw_tex2(const Mesh* m, Mtx model, const Texture* base, const Texture* detail, float detail_scale,
                   GXColor tint, bool lit);
// alpha-tested cutouts (foliage cards, fences): texels under 50% alpha are discarded and write no
// depth. turn it back off after drawing them
void gfx_alpha_cutout(bool on);

// glossy highlight for the meshes drawn next, with any gfx_draw* call: 0 = matte (the default at
// the start of every frame), about 0.25 skin and hair, 0.5 lacquered wood and paint, 0.9 wet or
// polished. the highlight follows the sun and takes its colour. set it back to 0 when done
void gfx_gloss(float amount);

// soft round shadow on the ground (y = pos.y): crowds, small props, anything far away
void gfx_shadow_blob(V3 pos, float radius, float alpha);

// real shadows for the things the eye is on (players, hero props). each frame, BEFORE the scene's
// first gfx_camera:
//     int s = gfx_shadow_begin(center, radius);   // a sphere that contains the caster
//     ...draw the caster exactly as usual (peb_draw, gfx_draw*)...   it renders as a silhouette
//     gfx_shadow_end();
// then, inside the scene, after the ground and before transparent things:
//     gfx_shadow_cast(s, ground_y, 0.45f);        // in every viewport that should show it
// up to GFX_SHADOW_SLOTS casters a frame; begin returns -1 when they are used up (fall back to a
// blob). the shadow is the caster's true outline thrown along the sun ray onto the plane
// y = ground_y, so it stretches at golden hour and moves away from a jumping character
#define GFX_SHADOW_SLOTS 8
int  gfx_shadow_begin(V3 center, float radius);
void gfx_shadow_end(void);
void gfx_shadow_cast(int slot, float ground_y, float strength);
// loads the position and normal matrices for a model (and the gloss lookup when gloss is on).
// code that sets up one material and then issues many of its own draws calls this per part
void gfx_load_model(Mtx model);
// true while a silhouette is being drawn: code that issues its own gx draws should draw flat
// white with no texture, or skip parts that cast nothing (faces, decals, glows)
bool gfx_in_shadow_pass(void);

// camera-facing quad; NULL tex = soft round dot
void gfx_billboard(V3 pos, float w, float h, float angle, GXColor c, const Texture* tex);
// many quads sharing one texture in one draw. promise the count, then add exactly that many
void gfx_quads_begin(const Texture* tex, int count);
void gfx_quad(V3 pos, float w, float h, float angle, GXColor c);        // faces the camera
void gfx_quad_ground(V3 pos, float rx, float rz, GXColor c);            // flat on y = pos.y
void gfx_quads_end(void);

// glow: bright parts of the 3d scene bleed light (sun on water, sand, white walls, fire, lamps).
// 0 = off. applied once per frame to everything drawn before the first d2_begin, so huds and
// menus stay crisp. the world sets it per time of day; a game may override it for its scene
void gfx_bloom(float amount);
void gfx_post(void);   // engine hook: d2_begin and gfx_frame_end call it

// 3d inside a ui rectangle (portraits, previews). clears depth there, sets the
// viewport; set a camera, draw, then call gfx_inset_end to go back to 2d
void gfx_inset_begin(float x, float y, float w, float h);
void gfx_inset_round(float cx, float cy, float r);   // the same, nothing shows outside the circle
void gfx_inset_end(void);

// ---- textures ----
struct Texture { GXTexObj obj; void* data; u32 size; u16 w, h; u8 fmt; };
// rgba is linear 8:8:8:8. fmt: GX_TF_RGBA8, GX_TF_RGB5A3, GX_TF_RGB565, GX_TF_I8, GX_TF_IA8
void tex_create(Texture* t, int w, int h, const u8* rgba, u8 fmt, bool repeat, bool bilinear);
// same, with up to `levels` box-filtered mip levels (smallest 8 texels): use it for anything seen at a
// distance or at an angle, so it stays sharp up close and never shimmers far away. w and h powers of two
void tex_create_mip(Texture* t, int w, int h, const u8* rgba, u8 fmt, bool repeat, int levels);
void tex_update(Texture* t, const u8* rgba);       // same size/format re-upload (not for mipmapped textures)
void tex_free(Texture* t);                         // releases the pixels and zeroes t; safe on an empty texture
void tex_bind(const Texture* t, u8 map);
extern Texture g_tex_white, g_tex_dot, g_tex_ramp, g_tex_fade;

// ---- stats ----
u32 gfx_frame_count(void);
u32 gfx_tris_last_frame(void);
u32 gfx_draws_last_frame(void);       // mesh draws + direct quads
// code that issues its own gx draws reports them here so the frame budget sees the true cost
void gfx_count(u32 tris, u32 draws);

#endif
