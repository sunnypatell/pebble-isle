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

// surface textures of hair and headwear: tone around mid grey, multiplied into the tint
enum { HT_NONE, HT_STRAND, HT_CURL, HT_KNIT, HT_STRAW, HT_COUNT };

// a part with up to three layers: tinted by a per-peb color, fixed vertex colors, and a
// springy bit (pompom, ponytail) that swings around its pivot
typedef struct {
    Mesh* tint;
    Mesh* fixed;
    Mesh* dangle;
    bool  dangle_tinted;
    u8    tint_tex, fixed_tex, dangle_tex;
    V3    pivot;          // dangle pivot in head space
    float swing;          // how much the dangle reacts
} PartMesh;

// a left/right pair drawn with one call through the matrix palette (pebs_draw.c)
typedef struct { f32* pos; f32* nrm; u8* clr; void* dl; u32 dl_size, ntris, bytes; u16 nverts; } PairMesh;

// bodies are modelled at these bone lengths; draws stretch each bone to the peb's own
#define LIMB_TORSO_LEN     0.235f
#define LIMB_LEN_UPPER_ARM 0.152f
#define LIMB_LEN_FOREARM   0.142f
#define LIMB_LEN_THIGH     0.193f
#define LIMB_LEN_SHIN      0.181f
// the matrices of a skinned body draw: torso and arms, then hips and legs. the hem slots let a
// shirt's lower edge ride up on a raised thigh
enum { BU_TORSO, BU_HEAD, BU_ARM_R, BU_ARM_L, BU_ELBOW_R, BU_ELBOW_L, BU_FORE_R, BU_FORE_L, BU_HEM_R, BU_HEM_L, BU_COUNT };
enum { BL_HIPS, BL_THIGH_R, BL_THIGH_L, BL_KNEE_R, BL_KNEE_L, BL_SHIN_R, BL_SHIN_L, BL_FOOT_R, BL_FOOT_L, BL_COUNT };
// pairs of hands, right then left
enum { HANDS_REST, HANDS_FIST, HANDS_OPEN, HANDS_WAVE, HANDS_HOLD, HANDS_COUNT };
#define NOSE_STYLES        8
#define HAIR_FITS          3
enum { FHS_STACHE, FHS_BEARD, FHS_SHORT, FHS_GOATEE, FHS_CHIN, FHS_STRAP, FH_SHELLS };

typedef struct {
    Mesh* head[PEB_FACES][PL_COUNT];         // uv mapped face head per face shape
    Mesh* head_haired[PEB_FACES][PL_COUNT];  // the same without the crown, for under hair
    Mesh* head_front[PEB_FACES][PL_COUNT];   // its front half, where the second face pass draws (hero, full)
    Mesh* ears[PL_COUNT];
    Mesh* shirt[PEB_BODIES][3][PL_COUNT];  // skinned torso, neck and arms: [body][0 plain, 1 gold, 2 prism][lod]
    Mesh* legs[PEB_BODIES][PL_COUNT];      // skinned hips, legs and shoes
    Mesh* trim[PEB_BODIES][PL_COUNT];      // unskinned extras (none at the moment)
    PairMesh* hands[HANDS_COUNT][PL_COUNT];
    Mesh* fhair[FH_SHELLS][PEB_FACES][PL_COUNT];   // facial hair over the jaw, its outline in the texture's alpha
    Mesh* lip[FH_SHELLS][PEB_FACES][PL_COUNT];     // and over the lip
    Mesh* nose[2][NOSE_STYLES][PL_COUNT];          // raised nose, the same with and without ears (NULL for drawn styles)
    Mesh* blob;                            // paint splat
    Mesh* dummy;                           // one degenerate triangle (state priming)
    PartMesh hair[PEB_HAIRS][HAIR_FITS][PL_COUNT]; // [style][loose, under a hat, under a band][lod]
    PartMesh hat[PEB_HATS][2][PL_COUNT];   // [hat][fitted over flattened hair][lod]
    Mesh* glasses[PEB_GLASSES][PL_COUNT];  // frames in front of the eyes (hero..med)
    Mesh* earrings[PL_COUNT];              // a stud on each lobe (hero, full)
} PebMeshes;
extern PebMeshes g_pm;

// ---- mesh building, boot only
// a builder that averages normals over the faces. rest, when given, holds each bone's offset in a
// shared rest pose and the colour's alpha names the vertex's bone
void  pb_begin(const V3* rest);
int   pb_count(void);
int   pb_v(V3 p, GXColor c);
int   pb_uv(V3 p, GXColor c, float u, float v);
void  pb_tri(int a, int b, int c);
void  pb_quad(int a, int b, int c, int d);
void  pb_rows(int a, int b, int n, bool closed);   // joins two rows of n vertices
void  pb_weld(int a, int b);                       // b shades like a (texture seams, poles)
int   pb_copy(int a, float shade);                 // the same place again, to face the other way
void  pb_paint(int a, GXColor c);                  // recolours by the vertex's shade
Mesh* pb_end(void);
void  pb_done(void);
GXColor grey(float k);
void build_bodies(void);
void build_hair_style(int style);
void build_hair_textures(void);
void build_hat_textures(void);
void build_satin_textures(void);
extern Texture g_tex_strand, g_tex_curl, g_tex_knit, g_tex_straw;
float hairline(int style, float yaw);              // the pitch hair starts at
void build_hat(int hat);
void build_glasses(int st);
void build_earrings(void);

void pebs_mesh_init(void);
bool pebs_mesh_step(void);       // one builder per call; true when every mesh exists
V3 skull(float yaw, float pitch, float f);
V3 skull_shape(float yaw, float pitch, float f, int shape);
float hair_surface(int style, float yaw, float pitch);   // full hair radius factor, 1 = skin
int peb_face_shape(const Peb* p);
int peb_facial_hair(const Peb* p);
int peb_glasses(const Peb* p);         // effective glasses style, 0 = none (v1 extra bits mapped)
int fh_shell(int style);               // facial hair style -> shell, -1 = none
// the part of the face a facial hair texture covers: yaw either side, pitch from top to bottom
typedef struct { float yaw, top, bottom; } FhWindow;
extern const FhWindow FH_JAW[FH_SHELLS], FH_LIP;
V3 ear_lobe(int sd);
// hats that cover the crown swap the hair for its trimmed variant
bool hat_covers_hair(int hat);
void hat_fit(Mtx out, int hat, int hair);   // per hair style placement of accessories on full hair
void peb_portrait_yaw(const Peb* p, float x, float y, float w, float h, float yaw);
bool hair_covers_ears(int hair);
bool hair_bares_crown(int hair);        // scalp shows on top: draw the whole head
#define HAIR_FLAT 0.05f                 // hair pressed under a hat, over the skull's radius
float hairline_hi(float yaw);           // above it every style but the bare-crowned ones hides the scalp
float hair_top(int hair);               // head-space height of the hair top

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
void face_draw_head(const Peb* p, const Rig* r, const Mesh* m, const Mesh* second, int lod, Mtx head_mtx, GXColor skin);
void facial_hair_draw(const Peb* p, PebFace face, int lod, Mtx head_mtx, GXColor tint);   // after the head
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
V3 limb_ik(V3 a, V3* t, float l1, float l2, V3 pole, V3* plane);   // the middle joint of a limb

// ---- lean part drawing (pebs_draw.c)
void lean_begin(void);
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
void skin_compact(Mesh* m);      // the same for a skinned mesh: vertex alpha is the matrix slot
// materials for the parts drawn next
void lean_plain(bool gloss);     // one tint
void lean_textured(int tex, bool sheen);  // one tint times an HT_* texture; the sheen is broken up by it
void lean_inks(const GXColor c[4], int finish);   // skinned bodies: four colours picked by the vertex masks
void lean_end(void);
void lean_skin(const Mesh* m, Mtx* w, int n);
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
void mtx_basis(Mtx out, V3 x, V3 y, V3 z, V3 pos);
GXColor peb_skin(const Peb* p);
GXColor peb_hair_color(const Peb* p);
GXColor peb_brow_color(const Peb* p);

#endif
