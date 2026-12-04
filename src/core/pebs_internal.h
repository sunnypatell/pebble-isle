// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_PEBS_INTERNAL_H
#define PI_PEBS_INTERNAL_H

// shared between the pebs_* files only. public api lives in pebs.h / crowd.h

#include "pebs.h"
#include "gfx.h"
#include "pebs_raster.h"

// detail levels: hero for close-ups, then the three crowd.h lods
enum { PL_HERO, PL_FULL, PL_MED, PL_FAR, PL_COUNT };

extern const GXColor PEB_SKIN[PEB_SKINS];
extern const GXColor PEB_OUTFIT[PEB_OUTFITS];
extern const GXColor PEB_HAIR_RGB[PEB_HAIR_COLORS];
#define OUTFIT_GOLD 10
#define OUTFIT_PRISM 11

// head ellipsoid radii (head space, centered on the origin)
#define HX 0.122f
#define HY 0.148f
#define HZ 0.132f

// a part with up to three layers: tinted by a per-peb color, fixed vertex colors, and a
// springy bit (pompom, ponytail) that swings around its pivot
typedef struct {
    Mesh* tint;
    Mesh* fixed;
    Mesh* dangle;
    bool  dangle_tinted;
    V3    pivot;          // dangle pivot in head space
    float swing;          // how much the dangle reacts
} PartMesh;

// a left/right pair drawn with one call through the matrix palette (pebs_draw.c)
typedef struct { f32* pos; f32* nrm; u8* clr; void* dl; u32 dl_size, ntris, bytes; u16 nverts; } PairMesh;

// limb capsules are built at unit bone length, tapered from joint a (y 0) to joint b (y 1)
enum { LIMB_UPPER_ARM, LIMB_FOREARM, LIMB_THIGH, LIMB_SHIN, LIMB_COUNT };
#define LIMB_LEN_UPPER_ARM 0.152f
#define LIMB_LEN_FOREARM   0.142f
#define LIMB_LEN_THIGH     0.193f
#define LIMB_LEN_SHIN      0.181f
#define NECK_LEN           0.14f
#define NOSE_STYLES        8
enum { FHS_STACHE, FHS_BEARD, FHS_SHORT, FHS_GOATEE, FHS_CHIN, FHS_STRAP, FH_SHELLS };

typedef struct {
    Mesh* head[PEB_FACES][PL_COUNT];       // uv mapped face head per face shape
    Mesh* headx[PL_COUNT];                 // ears and nose (skin)
    Mesh* neck[PL_COUNT];
    Mesh* shirt[PEB_BODIES][3][PL_COUNT];  // [body][0 plain, 1 gold, 2 prism][lod], outfit tinted
    Mesh* trim[PEB_BODIES][PL_COUNT];      // collars, plackets, zips: fixed colors
    Mesh* pants[PL_COUNT];                 // hips, pants tinted
    Mesh* limb[LIMB_COUNT][PL_COUNT];
    Mesh* hand[2][PL_COUNT];               // [0] right (-x), [1] left (+x); fingers toward -y
    Mesh* shoe[PL_COUNT];
    Mesh* sole[PL_COUNT];
    Mesh* fhair[FH_SHELLS][PEB_FACES][PL_COUNT];   // facial hair shells built on each jaw
    Mesh* nose[2][NOSE_STYLES][PL_COUNT]; // [with ears] raised nose (styles 6-7 and med lod: ears only)
    // left/right pairs drawn in one call each (matrix palette)
    PairMesh* limb_pair[LIMB_COUNT][PL_COUNT];
    PairMesh* hand_pair[PL_COUNT];
    PairMesh* shoe_pair[PL_COUNT];
    PairMesh* sole_pair[PL_COUNT];
    Mesh* blob;                            // paint splat
    Mesh* dummy;                           // one degenerate triangle (state priming)
    PartMesh hair[PEB_HAIRS][2][PL_COUNT]; // [style][under a hat][lod]
    PartMesh hat[PEB_HATS][2][PL_COUNT];   // [hat][fitted over flattened hair][lod]
    Mesh* glasses[PEB_GLASSES][PL_COUNT];  // frames in front of the eyes (hero..med)
    Mesh* earrings[PL_COUNT];              // a stud on each lobe (hero, full)
} PebMeshes;
extern PebMeshes g_pm;

void pebs_mesh_init(void);
bool pebs_mesh_step(void);       // one builder per call; true when every mesh exists
V3 skull(float yaw, float pitch, float f);
V3 skull_shape(float yaw, float pitch, float f, int shape);
float hair_surface(int style, float yaw, float pitch);   // full hair radius factor, 1 = skin
int peb_face_shape(const Peb* p);
int peb_facial_hair(const Peb* p);
int peb_glasses(const Peb* p);         // effective glasses style, 0 = none     // effective PEB_FACIAL_HAIRS style (v1 extra bits mapped)
int fh_shell(int style);               // facial hair style -> shell, -1 = none
// hats that cover the crown swap the hair for its trimmed variant
bool hat_covers_hair(int hat);
void hat_fit(Mtx out, int hat, int hair);   // per hair style placement of accessories on full hair
void peb_portrait_yaw(const Peb* p, float x, float y, float w, float h, float yaw);
bool hair_covers_ears(int hair);
float hair_top(int hair);               // head-space height of the hair top (hat placement)
float hair_shell(int hair);             // radius factor of the hair shell (band hats sit on it)

// ---- proportions (pebs.c)
typedef struct {
    float hs, ws;                         // height / build factors
    float ankle_h, thigh, shin, hip_y, hip_x;
    float torso_len, torso_wx, torso_wz;
    float shoulder_y, shoulder_x;
    float upper_arm, forearm;
    float limb_w;                         // limb thickness factor
    float head_y, head_z, head_s, head_sx;
    float foot_x;
} Build;
void peb_build(const Peb* p, Build* b);

// ---- rig (pebs_anim.c)
typedef struct {
    V3    root;               // whole body offset (hops, sitting, swimming)
    float yaw, pitch, roll;   // body orientation about the hips (pitch > 0 leans forward)
    float spin;               // whole-body turn including the feet (celebration spins)
    float sq;                 // squash (-) / stretch (+)
    float head_pitch, head_yaw, head_roll;
    V3    hand[2];            // hand targets in body space: [0] right (-x), [1] left (+x)
    V3    thumb[2];           // which way the thumb points (body space)
    V3    elbow_pole[2];
    V3    foot[2];            // ankle positions in root space (y = lift above the ground)
    float foot_pitch[2];
    V3    knee_pole;
    float feet_free;          // 1: feet ride with the body (swimming); 0: they stay on the ground
    PebFace face;
    float look_x, look_y;
    V3    dangle;             // spring offset for dangling parts (head space)
    float hair_lean;          // hair streaming back (glide, falls)
    float stars;              // dizzy stars alpha
} Rig;

struct PebInst;
// evaluates the procedural pose; inst may be NULL for stateless draws (portraits)
void rig_eval(const Peb* p, const PebPose* pose, const Build* b, struct PebInst* inst, Rig* r);

// per on-screen instance state: anim blending, locomotion phase, springs
typedef struct PebInst {
    const Peb* ptr;
    u32   hash;
    V3    wpos;
    u32   frame;
    bool  used;
    PebAnim anim;
    float since_switch;
    Rig   from;               // snapshot when the anim switched
    Rig   last;
    float phase;
    float charge_prev, release_t;
    V3    head_prev, head_vel;
    V3    spring, spring_v;
    float t_prev;
    V3    hand_w[2];          // where each hand was last drawn, world space
    u32   hand_frame;
} PebInst;
PebInst* inst_get(const Peb* p, u32 hash, V3 wpos);
void inst_frame(void);
u32 peb_hash(const Peb* p);

// ---- faces (pebs_face.c)
void face_init(void);
// draws the head with its face. lod picks the texture size, pupils follow the rig look
void face_draw_head(const Peb* p, const Rig* r, int lod, Mtx head_mtx, GXColor skin, GXColor outline);
bool face_init_step(u32 budget_us);     // builds sprites for up to budget_us; true when done
// studio icons: one feature group on skin (0 eyes, 1 brows, 2 mouth) in a 2d rect, from the sprites
void face_icon_draw(int kind, const Peb* p, float x, float y, float w, float h, GXColor tint);
u32 face_sprite_bytes(void);
u32 face_tris_last_frame(void);
u32 face_rasters_last_frame(void);

// ---- direct drawing for menus (studio thumbnails): pick lods, no per-instance state
enum { DRAW_STATELESS = 1, DRAW_BUST = 2, DRAW_SILHOUETTE = 4 };
void peb_draw_ex(const Peb* p, const PebPose* pose, Mtx world, int lod, int face_lod, int flags);
// every part transform a stateless draw would submit, without drawing. returns the count
int  peb_solve(const Peb* p, const PebPose* pose, Mtx world, int lod, Mtx* out, int max);

// ---- lean part drawing (pebs_draw.c)
void lean_begin(void);
void lean_gloss(bool on);        // re-primes with the skin/hair highlight on or off
void lean_bind(const Mesh* m);   // vertex arrays of a compact mesh
void lean_dirty(void);           // someone else changed the vertex descriptor
void mesh_compact(Mesh* m);      // re-encodes a built mesh into the compact layout
void pmesh_free(Mesh* m);         // drops a float mesh's buffers (sources of pairs)
void compact_done(void);         // releases the compaction scratch
void compact_release(void);      // frees the built display lists once the gpu has drained
void lean_load(Mtx model);       // view * model into the current slot (custom shaders)
void lean_draw(const Mesh* m, Mtx model, GXColor tint);
PairMesh* pair_build(const Mesh* a, const Mesh* b);
void lean_pair(const PairMesh* p, Mtx a, Mtx b, GXColor tint);
u32 pebs_tris_last_frame(void);
u32 pebs_draws_last_frame(void);

// ---- memory (pebs_draw.c): checked, zeroed, counted
void* pebs_alloc(u32 size, u32 align);
void  pebs_free(void* p, u32 size);
u32   pebs_mem_used(void);
u32   pebs_mem_peak(void);
void  face_cache_selftest(void);

const char* peb_sample_role(int i);   // "the coach", "grandpa"...

int peb_nose_style(const Peb* p);

// ---- helpers
void mtx_align_y(Mtx out, V3 a, V3 b, float r);   // y 0..1 from a to b, x/z scaled by r
// y 0..len0 (a mesh built at its real length) from a to b, x/z scaled by kxz
void mtx_align_len(Mtx out, V3 a, V3 b, float len0, float kxz);
void mtx_basis(Mtx out, V3 x, V3 y, V3 z, V3 pos);
GXColor peb_skin(const Peb* p);
GXColor peb_hair_color(const Peb* p);
GXColor peb_brow_color(const Peb* p);

#endif
