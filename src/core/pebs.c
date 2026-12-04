// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// pebs: templated characters. a Peb is a dozen bytes; at draw time it picks shared part
// meshes, colors them, poses them with the procedural rig and solves the limbs with ik
#include "pebs_internal.h"
#include "mem.h"
#include "crowd.h"
#include "app.h"
#include "draw2d.h"
#include "fx.h"
#include "test.h"

#include <stdio.h>
#include <ogc/lwp_watchdog.h>

u32 g_peb_prof_rig_us, g_peb_prof_draw_us, g_peb_prof_n;

// ------------------------------------------------------------------ palettes

const GXColor PEB_SKIN[PEB_SKINS] = {
    {250, 222, 200, 255}, {242, 204, 172, 255}, {230, 184, 146, 255}, {210, 158, 116, 255},
    {186, 130, 92, 255}, {152, 102, 70, 255}, {116, 76, 52, 255}, {84, 56, 40, 255}};
// mii-compatible order for imports: red, orange, yellow, green, sky, blue, pink, purple,
// white, charcoal; then the unlockable gold and iridescent finishes
const GXColor PEB_OUTFIT[PEB_OUTFITS] = {
    {196, 62, 60, 255}, {224, 124, 56, 255}, {228, 186, 70, 255}, {78, 148, 86, 255},
    {86, 158, 208, 255}, {48, 82, 156, 255}, {222, 120, 150, 255}, {120, 90, 168, 255},
    {238, 238, 234, 255}, {62, 64, 72, 255}, {236, 190, 84, 255}, {200, 192, 226, 255}, {34, 34, 38, 255}};
// natural first, fun last
const GXColor PEB_HAIR_RGB[PEB_HAIR_COLORS] = {
    {40, 33, 30, 255}, {70, 48, 36, 255}, {112, 76, 48, 255}, {136, 62, 40, 255}, {192, 110, 56, 255},
    {218, 182, 112, 255}, {146, 144, 150, 255}, {224, 222, 218, 255}, {66, 112, 178, 255}, {206, 100, 140, 255}};

static const char* NAMES[] = {
    "Marco", "Dana", "Theo", "Priya", "Jonas", "Lena", "Omar", "Ines", "Felix", "Hana",
    "Rafa", "Kai", "Nadia", "Bruno", "Elena", "Yusuf", "Mila", "Tomas", "Aiko", "Diego",
    "Ruth", "Sam", "Noor", "Ivan", "Greta", "Luca", "Zara", "Ben", "Mei", "Oscar",
    "Lucia", "Abe", "Vera", "Hugo", "Asha", "Ken", "Rosa", "Femi", "Ada", "Nico",
    "June", "Pablo", "Talia", "Seb", "Ingrid", "Malik", "Cleo", "Arlo", "Yuki", "Dev",
    "Freya", "Leo", "Amara", "Wes", "Sanne", "Joel", "Rina", "Otto", "Lila", "Cyrus",
    "Esme", "Tariq", "Nell", "Jago", "Kira", "Milo", "Saoirse", "Bo", "Anouk", "Remy",
    "Gwen", "Idris", "Maeve", "Ravi", "Tess", "Emil", "Laila", "Finn", "Odile", "Jun"};

// ------------------------------------------------------------------ small helpers

int peb_nose_style(const Peb* p) { return p->nose % NOSE_STYLES; }
int peb_face_shape(const Peb* p) { return p->face % PEB_FACES; }

int peb_facial_hair(const Peb* p) {
    if (p->facial_hair) return p->facial_hair % PEB_FACIAL_HAIRS;
    if (p->extra & PEB_EXTRA_BEARD) return 2;
    if (p->extra & PEB_EXTRA_MUSTACHE) return 1;
    return 0;
}

int peb_glasses(const Peb* p) {
    if (p->glasses) return p->glasses % PEB_GLASSES;
    return (p->extra & PEB_EXTRA_GLASSES) ? 1 : 0;
}

static s8 clamp_adj(s8 v) { return (s8)clampi(v, PEB_ADJ_MIN, PEB_ADJ_MAX); }

void peb_sanitize(Peb* p) {
    p->name[sizeof p->name - 1] = 0;
    for (int i = 0; p->name[i]; i++)
        if ((u8)p->name[i] < 0x20 || (u8)p->name[i] > 0x7e) p->name[i] = '?';
    p->skin %= PEB_SKINS; p->outfit %= PEB_OUTFITS; p->body %= PEB_BODIES; p->eyes %= PEB_EYES;
    p->brows %= PEB_BROWS; p->mouth %= PEB_MOUTHS; p->hair %= PEB_HAIRS; p->hair_color %= PEB_HAIR_COLORS;
    p->hat %= PEB_HATS; p->extra &= 0x7f;
    p->face %= PEB_FACES; p->nose %= PEB_NOSES; p->facial_hair %= PEB_FACIAL_HAIRS; p->glasses %= PEB_GLASSES;
    p->eye_color %= PEB_EYE_COLORS;
    p->eye_size = clamp_adj(p->eye_size); p->eye_y = clamp_adj(p->eye_y); p->eye_gap = clamp_adj(p->eye_gap);
    p->eye_tilt = clamp_adj(p->eye_tilt); p->brow_size = clamp_adj(p->brow_size); p->brow_y = clamp_adj(p->brow_y);
    p->brow_gap = clamp_adj(p->brow_gap); p->brow_tilt = clamp_adj(p->brow_tilt); p->nose_size = clamp_adj(p->nose_size);
    p->nose_y = clamp_adj(p->nose_y); p->mouth_size = clamp_adj(p->mouth_size); p->mouth_y = clamp_adj(p->mouth_y);
    p->flags &= PEB_FLAG_HAIR_FLIP | PEB_FLAG_EARRINGS | PEB_FLAG_MOLE | PEB_FLAG_LIP_MASK;
}

u32 peb_hash(const Peb* p) {
    const u8* b = (const u8*)p;
    u32 h = 2166136261u;
    for (int i = 0; i < (int)sizeof(Peb); i++) { h ^= b[i]; h *= 16777619u; }
    return h;
}

GXColor peb_skin(const Peb* p) { return PEB_SKIN[p->skin % PEB_SKINS]; }
GXColor peb_hair_color(const Peb* p) { return PEB_HAIR_RGB[p->hair_color % PEB_HAIR_COLORS]; }
GXColor peb_brow_color(const Peb* p) {
    GXColor h = peb_hair_color(p);
    // brows read a touch darker than the hair; very light hair keeps some contrast
    float k = (h.r + h.g + h.b) > 560 ? 0.72f : 0.82f;
    return color_scale(h, k);
}
GXColor peb_favorite_color(const Peb* p) { return PEB_OUTFIT[p->outfit % PEB_OUTFITS]; }


static GXColor pants_color(const Peb* p) {
    int o = p->outfit % PEB_OUTFITS, body = p->body % PEB_BODIES;
    if (body == 2) return color_scale(o == 8 ? rgb(70, 74, 86) : PEB_OUTFIT[o], o == 9 ? 1.0f : 0.5f);   // track pants
    static const u8 shorts[PEB_OUTFITS] = {0, 0, 1, 2, 1, 2, 0, 2, 0, 1, 1, 0};
    static const u8 chinos[PEB_OUTFITS] = {1, 0, 0, 1, 0, 1, 2, 1, 1, 1, 0, 2};
    static const GXColor opts[3] = {{60, 72, 104, 255}, {184, 166, 132, 255}, {88, 90, 98, 255}};
    return opts[body == 0 ? shorts[o] : chinos[o]];
}

static GXColor shoe_color(const Peb* p) {
    static const GXColor opts[4] = {{238, 238, 234, 255}, {60, 62, 70, 255}, {128, 88, 60, 255}, {196, 62, 60, 255}};
    int body = p->body % PEB_BODIES, o = p->outfit % PEB_OUTFITS;
    // dark outfits get white trainers
    if (o == 9 || o == 12) return opts[0];
    if (body == 1) return opts[(p->outfit + p->skin) % 2 ? 2 : 1];
    return opts[(p->outfit * 3 + p->eyes) % 5 == 0 ? 3 : (p->outfit % 3 == 0 ? 1 : 0)];
}

// ------------------------------------------------------------------ proportions

void peb_build(const Peb* p, Build* b) {
    float hs = 0.88f + 0.24f * p->height / 255.0f;
    float ws = 0.84f + 0.36f * p->width / 255.0f;
    b->hs = hs; b->ws = ws;
    float hl = 1 + (hs - 1) * 1.25f;
    b->ankle_h = 0.046f;
    b->thigh = LIMB_LEN_THIGH * hl;
    b->shin = LIMB_LEN_SHIN * hl;
    b->hip_y = b->ankle_h + b->thigh + b->shin - 0.004f;
    b->hip_x = 0.06f * (1 + (ws - 1) * 0.7f);
    b->torso_len = 0.235f * (1 + (hs - 1) * 0.85f);
    b->torso_wx = 1 + (ws - 1) * 0.85f;
    b->torso_wz = 1 + (ws - 1) * 0.75f;
    b->shoulder_y = b->hip_y + b->torso_len * 0.915f;
    b->shoulder_x = 0.139f * b->torso_wx;
    float ha = 1 + (hs - 1) * 0.95f;
    b->upper_arm = 0.152f * ha;
    b->forearm = 0.142f * ha;
    b->limb_w = 1 + (ws - 1) * 0.8f;
    b->head_s = 1 + (hs - 1) * 0.18f;
    b->head_sx = 1 + (ws - 1) * 0.12f;
    // a short visible neck between the collar and the jaw
    b->head_y = b->hip_y + b->torso_len * 1.0f + 0.222f * b->head_s;
    b->head_z = 0.006f;
    b->foot_x = 0.072f * (1 + (ws - 1) * 0.5f);
}

float peb_hip_height(const Peb* p) {
    Build b;
    peb_build(p, &b);
    return b.hip_y;
}

float peb_height(const Peb* p) {
    Build b;
    peb_build(p, &b);
    return b.head_y + (HY + (hair_top(p->hair % PEB_HAIRS) - HY) * 0.7f) * b.head_s;
}

// ------------------------------------------------------------------ api: templates

void pose_reset(PebPose* pose) { memset(pose, 0, sizeof *pose); }

void peb_default(Peb* p) {
    memset(p, 0, sizeof *p);
    snprintf(p->name, sizeof p->name, "Sam");
    p->skin = 1;
    p->outfit = 4;
    p->body = 0;
    p->eyes = 0;
    p->brows = 0;
    p->mouth = 0;
    p->hair = 1;
    p->hair_color = 1;
    p->height = p->width = 128;
}

const char* peb_random_name(u32 seed) {
    u32 h = seed * 2654435761u;
    h ^= h >> 15;
    return NAMES[h % ARRAY_LEN(NAMES)];
}

static int pick(Rng* r, const u8* w, int n) {
    int tot = 0;
    for (int i = 0; i < n; i++) tot += w[i];
    int k = rng_int(r, tot);
    for (int i = 0; i < n; i++) { if (k < w[i]) return i; k -= w[i]; }
    return 0;
}

void peb_random(Peb* p, u32 seed) {
    Rng r = {seed * 2654435761u + 0x9e3779b9u};
    rng_u32(&r);
    peb_default(p);
    snprintf(p->name, sizeof p->name, "%s", peb_random_name(seed));
    static const u8 W_OUTFIT[PEB_OUTFITS] = {10, 9, 7, 10, 10, 10, 7, 8, 8, 10, 2, 2, 6};
    static const u8 W_HAIR[PEB_HAIRS] = {5, 22, 12, 10, 16, 12, 8, 6, 5, 3, 8, 12, 8, 6, 6, 4, 6, 5, 6, 8, 3, 2, 3, 3};
    static const u8 W_HAIRC[PEB_HAIR_COLORS] = {18, 18, 14, 7, 6, 10, 8, 5, 2, 2};
    static const u8 W_HAT[PEB_HATS] = {50, 10, 7, 6, 6, 4, 4, 5, 3, 2};
    static const u8 W_EYES[PEB_EYES] = {20, 12, 12, 12, 10, 10, 3, 2, 8, 8, 6, 6, 6, 6, 6, 6};
    static const u8 W_MOUTH[PEB_MOUTHS] = {22, 16, 14, 14, 8, 3, 8, 10, 6, 6, 8, 4};
    p->skin = rng_int(&r, PEB_SKINS);
    p->outfit = pick(&r, W_OUTFIT, PEB_OUTFITS);
    p->body = rng_int(&r, PEB_BODIES);
    p->eyes = pick(&r, W_EYES, PEB_EYES);
    p->brows = rng_int(&r, PEB_BROWS);
    p->mouth = pick(&r, W_MOUTH, PEB_MOUTHS);
    p->hair = pick(&r, W_HAIR, PEB_HAIRS);
    p->hair_color = pick(&r, W_HAIRC, PEB_HAIR_COLORS);
    p->hat = pick(&r, W_HAT, PEB_HATS);
    p->height = (u8)clampi(128 + (int)((rng_f(&r) + rng_f(&r) + rng_f(&r) - 1.5f) * 120), 20, 235);
    p->width = (u8)clampi(128 + (int)((rng_f(&r) + rng_f(&r) - 1.0f) * 120), 30, 230);
    bool older = p->hair_color == 6 || p->hair_color == 7;
    p->extra = 0;
    if (rng_f(&r) < 0.2f) p->extra |= PEB_EXTRA_GLASSES;
    if (rng_f(&r) < 0.1f) p->extra |= PEB_EXTRA_BLUSH;
    if (rng_f(&r) < 0.1f) p->extra |= PEB_EXTRA_FRECKLES;
    if (rng_f(&r) < (older ? 0.7f : 0.04f)) p->extra |= PEB_EXTRA_LINES;
    float fh = rng_f(&r);
    if (fh < 0.08f) p->extra |= PEB_EXTRA_BEARD | PEB_EXTRA_MUSTACHE;
    else if (fh < 0.16f) p->extra |= PEB_EXTRA_MUSTACHE;
    else if (fh < 0.24f) p->extra |= PEB_EXTRA_STUBBLE;
    // bun, ponytail and long hair rarely go with a mustache; keep the combos believable
    if ((p->hair == 3 || p->hair == 5 || p->hair == 6) && (p->extra & (PEB_EXTRA_BEARD | PEB_EXTRA_MUSTACHE)))
        p->extra &= ~(PEB_EXTRA_BEARD | PEB_EXTRA_MUSTACHE);
}

// ------------------------------------------------------------------ ik

// two-bone ik: joint a, target t, bone lengths, pole hint. returns the middle joint
static V3 ik2(V3 a, V3* t, float l1, float l2, V3 pole) {
    V3 d = v3_sub(*t, a);
    float len = v3_len(d);
    float maxl = (l1 + l2) * 0.998f, minl = fabsf(l1 - l2) + 0.002f;
    if (len < 1e-5f) { d = v3(0, -1, 0); len = 1e-5f; }
    V3 dir = v3_scale(d, 1.0f / len);
    if (len > maxl) { len = maxl; *t = v3_add(a, v3_scale(dir, len)); }
    if (len < minl) { len = minl; *t = v3_add(a, v3_scale(dir, len)); }
    float c = (l1 * l1 + len * len - l2 * l2) / (2 * l1 * len);
    c = clampf(c, -1, 1);
    float s = sqrtf(1 - c * c);
    V3 pp = v3_sub(pole, v3_scale(dir, v3_dot(pole, dir)));
    if (v3_len(pp) < 1e-5f) pp = fabsf(dir.y) < 0.9f ? v3(0, 1, 0) : v3(0, 0, 1);
    pp = v3_norm(pp);
    return v3_add(a, v3_add(v3_scale(dir, l1 * c), v3_scale(pp, l1 * s)));
}

// ------------------------------------------------------------------ drawing

typedef struct {
    Mtx root;          // world * root offset * squash
    Mtx body;          // root * hip pivot * attitude
    Mtx head;
    int lod;
    bool edges;
    GXColor paint;
    float paint_k;
    bool sil;          // locked-item silhouette: every part in one flat color
    GXColor sil_col;
} Ctx;

// record mode (pebs fuzzing): parts store their final transforms instead of drawing
static Mtx* s_rec;
static int s_rec_n, s_rec_max;

static bool record(Mtx w) {
    if (!s_rec) return false;
    if (s_rec_n < s_rec_max) guMtxCopy(w, s_rec[s_rec_n++]);
    return true;
}

static GXColor painted(Ctx* c, GXColor col, float k) {
    if (c->sil) return c->sil_col;
    if (c->paint_k <= 0) return col;
    return color_lerp(col, c->paint, c->paint_k * k);
}

static void part(Ctx* c, const Mesh* m, Mtx local_or_null, Mtx parent, GXColor col, float paintk) {
    if (!m) return;
    Mtx w;
    if (local_or_null) mtx_mul(w, parent, local_or_null);
    else guMtxCopy(parent, w);
    if (record(w)) return;
    lean_draw(m, w, painted(c, col, paintk));
}

static void draw_partmesh(Ctx* c, const PartMesh* pm, Mtx m, GXColor tint, const Rig* r, float lean_k) {
    if (pm->tint) part(c, pm->tint, NULL, m, tint, 0.5f);
    if (pm->fixed) part(c, pm->fixed, NULL, m, WHITE, 0.4f);
    if (pm->dangle) {
        Mtx a, rot, b, l, w;
        guMtxTrans(a, pm->pivot.x, pm->pivot.y, pm->pivot.z);
        float rx = (-r->dangle.z * 9.0f - r->hair_lean * lean_k) * pm->swing + r->dangle.y * 4.0f * pm->swing;
        float rz = r->dangle.x * 9.0f * pm->swing;
        mtx_trs_euler(rot, v3(0, 0, 0), v3(clampf(rx, -0.9f, 0.9f), 0, clampf(rz, -0.8f, 0.8f)), v3(1, 1, 1));
        guMtxTrans(b, -pm->pivot.x, -pm->pivot.y, -pm->pivot.z);
        mtx_mul(l, a, rot);
        mtx_mul(l, l, b);
        mtx_mul(w, m, l);
        part(c, pm->dangle, NULL, w, pm->dangle_tinted ? tint : WHITE, 0.4f);
    }
}

static const float LIMB_LEN[LIMB_COUNT] = {LIMB_LEN_UPPER_ARM, LIMB_LEN_FOREARM, LIMB_LEN_THIGH, LIMB_LEN_SHIN};

// world matrix for a limb capsule from joint a to joint b (root space). capsules are modeled
// at the default bone length; thickness follows bone length and build
static void limb_mtx(Ctx* c, Mtx out, int which, V3 a, V3 b, float len_default, float wscale) {
    Mtx m;
    mtx_align_len(m, a, b, LIMB_LEN[which], wscale * len_default / LIMB_LEN[which]);
    mtx_mul(out, c->root, m);
}

// both sides of a limb segment in one draw
static void pair_part(Ctx* c, const PairMesh* pm, Mtx w[2], GXColor col, float paintk) {
    if (!pm) return;
    if (record(w[0])) { record(w[1]); return; }
    lean_pair(pm, w[0], w[1], painted(c, col, paintk));
}

static void update_springs(PebInst* in, Mtx head_world, float dt) {
    if (!in || dt <= 0) return;
    V3 hp = v3(head_world[0][3], head_world[1][3], head_world[2][3]);
    if (in->head_prev.x == 0 && in->head_prev.y == 0 && in->head_prev.z == 0) { in->head_prev = hp; return; }
    V3 vel = v3_scale(v3_sub(hp, in->head_prev), 1.0f / dt);
    if (v3_len(vel) > 30) vel = in->head_vel;   // teleported: don't fling the hair
    V3 acc = v3_scale(v3_sub(vel, in->head_vel), 1.0f / dt);
    in->head_prev = hp;
    in->head_vel = vel;
    // express the push in the head's own frame (x right, z forward)
    V3 ax = v3_norm(v3(head_world[0][0], head_world[1][0], head_world[2][0]));
    V3 az = v3_norm(v3(head_world[0][2], head_world[1][2], head_world[2][2]));
    V3 la = v3(v3_dot(acc, ax), acc.y, v3_dot(acc, az));
    const float k = 140.0f, damp = 7.0f;
    for (int i = 0; i < 3; i++) {
        float* x = &((float*)&in->spring)[i];
        float* v = &((float*)&in->spring_v)[i];
        float a = -k * *x - damp * *v - ((float*)&la)[i] * 0.0016f;
        *v += a * dt;
        *x += *v * dt;
        *x = clampf(*x, -0.05f, 0.05f);
    }
}

static void splats(Ctx* c, const Build* b, u32 seed) {
    int n = (int)(c->paint_k * 8 + 0.5f);
    for (int i = 0; i < n; i++) {
        u32 h = seed * 2654435761u + i * 0x9e3779b9u;
        h ^= h >> 13;
        float u = (h & 1023) / 1023.0f * TAU_F, yn = 0.15f + ((h >> 10) & 255) / 255.0f * 0.75f;
        float wx = 0.12f * b->torso_wx, wz = 0.088f * b->torso_wz;
        V3 n = v3(sinf(u), 0, cosf(u));
        V3 pos = v3(wx * sinf(u) * 1.03f, yn * b->torso_len, wz * cosf(u) * 1.03f + 0.006f);
        float s = 0.018f + ((h >> 18) & 15) * 0.0016f;
        Mtx m, w;
        V3 x = v3(n.z, 0, -n.x), y = v3(0, 1, 0);
        mtx_basis(m, v3_scale(x, s * 1.3f), v3_scale(y, s), v3_scale(n, s * 0.25f), pos);
        mtx_mul(w, c->body, m);
        if (!record(w)) lean_draw(g_pm.blob, w, c->paint);
    }
}

static void dizzy_stars(Ctx* c, float t) {
    Mtx id;
    mtx_identity(id);
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    for (int i = 0; i < 3; i++) {
        float a = t * 4.2f + i * TAU_F / 3;
        V3 p = mtx_apply(c->head, v3(cosf(a) * 0.17f, HY * 1.25f + 0.02f * sinf(a * 2), sinf(a) * 0.17f));
        gfx_billboard(p, 0.06f, 0.06f, t * 3 + i, rgba(255, 222, 90, 230), &g_tex_star);
    }
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

static float screen_height(const Peb* p, Mtx world) {
    V3 a = mtx_apply(world, v3(0, 0, 0)), b = mtx_apply(world, v3(0, 1, 0));
    float ax, ay, bx, by;
    if (!gfx_project(a, &ax, &ay) || !gfx_project(b, &bx, &by)) return 0;
    return sqrtf((ax - bx) * (ax - bx) + (ay - by) * (ay - by));
}


// lod picks the meshes, face_lod the face texture tier; a bust skips what a portrait can't see
static void draw_peb(const Peb* p, const PebPose* pose, Mtx world, int lod, int face_lod, int flags) {
    bool stateless = flags & DRAW_STATELESS, bust = flags & DRAW_BUST;
    int body_lod = bust && lod < PL_FULL ? PL_FULL : lod;
    u64 pt0 = gettime();
    Build b;
    peb_build(p, &b);
    PebInst* inst = NULL;
    u32 h = peb_hash(p);
    float dt = 0;
    if (!stateless) {
        V3 wpos = v3(world[0][3], world[1][3], world[2][3]);
        inst = inst_get(p, h, wpos);
        u32 fr = gfx_frame_count();
        dt = inst->frame == fr ? 0 : clampf((fr - inst->frame) * DT, 0, 0.1f);
    }
    Rig r;
    rig_eval(p, pose, &b, inst, &r);
    u64 pt1 = gettime();
    g_peb_prof_rig_us += (u32)ticks_to_microsecs(pt1 - pt0);
    g_peb_prof_n++;

    if (!s_rec) lean_begin();
    Ctx c;
    c.lod = lod;
    c.edges = false;
    c.sil = flags & DRAW_SILHOUETTE;
    c.sil_col = rgb(70, 78, 94);
    c.paint = pose->paint;
    c.paint.a = 255;
    c.paint_k = pose->paint.a / 255.0f;

    float sq = clampf(r.sq, -0.4f, 0.6f);
    float xz = 1.0f / sqrtf(1 + sq);
    Mtx t0, s0;
    mtx_trs(t0, r.root, r.spin, v3(xz, 1 + sq, xz));
    (void)s0;
    mtx_mul(c.root, world, t0);
    Mtx bl;
    mtx_trs_euler(bl, v3(0, b.hip_y, 0), v3(r.pitch, r.yaw, r.roll), v3(1, 1, 1));
    mtx_mul(c.body, c.root, bl);

    GXColor skin = peb_skin(p), hair = peb_hair_color(p);
    int o = p->outfit % PEB_OUTFITS, body = p->body % PEB_BODIES;
    GXColor shirt = PEB_OUTFIT[o];
    GXColor pants = pants_color(p), shoes = shoe_color(p);
    GXColor hairt = color_scale(hair, 1.1f);

    // torso: pants under the shirt
    Mtx ts, w;
    mtx_trs(ts, v3(0, 0, 0), 0, v3(b.torso_wx, b.torso_len / 0.235f, b.torso_wz));
    mtx_mul(w, c.body, ts);
    if (body_lod < PL_FAR) part(&c, g_pm.pants[body_lod], NULL, w, pants, 0.6f);
    int mode = o == OUTFIT_GOLD ? 1 : o == OUTFIT_PRISM ? 2 : 0;
    part(&c, g_pm.shirt[body][mode][lod], NULL, w, mode ? WHITE : shirt, 0.6f);
    if (g_pm.trim[body][lod] && lod < PL_MED) part(&c, g_pm.trim[body][lod], NULL, w, WHITE, 0.4f);
    c.lod = body_lod;

    c.lod = lod;
    // head on the neck
    float sy = b.shoulder_y - b.hip_y;
    V3 pivot = v3(0, sy + 0.035f, 0);
    Mtx hl, hrot, hoff;
    mtx_trs_euler(hrot, pivot, v3(r.head_pitch, r.head_yaw, r.head_roll), v3(1, 1, 1));
    mtx_trs(hoff, v3(0, b.head_y - b.hip_y - pivot.y, b.head_z), 0, v3(b.head_s * b.head_sx, b.head_s, b.head_s));
    mtx_mul(hl, hrot, hoff);
    mtx_mul(c.head, c.body, hl);
    c.lod = body_lod;
    // arms: both sides are solved first, then every segment type is one paired draw
    bool long_sleeve = body >= 2, far = lod == PL_FAR;
    GXColor sleeve = mode == 1 ? PEB_OUTFIT[OUTFIT_GOLD] : mode == 2 ? rgb(196, 188, 226) : shirt;
    Mtx wa[2], wf[2], wh[2];
    for (int i = 0; i < 2; i++) {
        float s = i ? 1.0f : -1.0f;
        V3 sh = mtx_apply(bl, v3(s * b.shoulder_x, sy, 0));
        V3 hand = mtx_apply(bl, r.hand[i]);
        V3 pole = mtx_apply_dir(bl, r.elbow_pole[i]);
        V3 el = ik2(sh, &hand, b.upper_arm, b.forearm, pole);
        if (inst) inst->hand_w[i] = mtx_apply(c.root, hand);
        if (far) {
            limb_mtx(&c, wa[i], LIMB_UPPER_ARM, sh, hand, (b.upper_arm + b.forearm) * 0.55f, b.limb_w);
            continue;
        }
        limb_mtx(&c, wa[i], LIMB_UPPER_ARM, sh, el, b.upper_arm, b.limb_w);
        limb_mtx(&c, wf[i], LIMB_FOREARM, el, hand, b.forearm, b.limb_w);
        // hand basis: fingers continue the forearm, thumb toward the rig's hint
        V3 fd = v3_norm(v3_sub(hand, el));
        V3 y = v3_scale(fd, -1);
        V3 th = mtx_apply_dir(bl, r.thumb[i]);
        V3 z = v3_sub(th, v3_scale(y, v3_dot(th, y)));
        if (v3_len(z) < 1e-4f) z = fabsf(y.z) < 0.9f ? v3(0, 0, 1) : v3(1, 0, 0);
        z = v3_norm(v3_sub(z, v3_scale(y, v3_dot(z, y))));
        V3 x = v3_cross(y, z);
        float hsz = 0.92f + 0.12f * b.limb_w;
        Mtx hm;
        mtx_basis(hm, v3_scale(x, hsz), v3_scale(y, hsz), v3_scale(z, hsz), hand);
        mtx_mul(wh[i], c.root, hm);
    }
    if (inst) inst->hand_frame = gfx_frame_count();
    pair_part(&c, g_pm.limb_pair[LIMB_UPPER_ARM][lod], wa, sleeve, 0.6f);
    if (!far) {
        pair_part(&c, g_pm.limb_pair[LIMB_FOREARM][lod], wf, long_sleeve ? sleeve : skin, 0.6f);
        pair_part(&c, g_pm.hand_pair[lod], wh, skin, 0.3f);
    }

    // legs
    if (!bust) {
        Mtx wt[2], ws[2], wsh[2];
        bool shorts = body == 0;
        for (int i = 0; i < 2; i++) {
            float s = i ? 1.0f : -1.0f;
            V3 hip = mtx_apply(bl, v3(s * b.hip_x, -0.004f, 0));
            // grounded feet cancel the root drop so crouching and sitting bend the knees instead
            V3 ank = v3_add(r.foot[i], v3(0, b.ankle_h - (r.feet_free > 0.5f ? 0 : r.root.y), 0));
            V3 pole = v3(sinf(r.yaw) * r.knee_pole.z + s * 0.08f, r.knee_pole.y, cosf(r.yaw) * r.knee_pole.z);
            V3 knee = ik2(hip, &ank, b.thigh, b.shin, pole);
            if (far) {
                limb_mtx(&c, wt[i], LIMB_THIGH, hip, ank, (b.thigh + b.shin) * 0.55f, b.limb_w);
                continue;
            }
            limb_mtx(&c, wt[i], LIMB_THIGH, hip, knee, b.thigh, b.limb_w);
            limb_mtx(&c, ws[i], LIMB_SHIN, knee, ank, b.shin, b.limb_w);
            Mtx fm, fr, ft, down;
            mtx_trs(ft, v3(ank.x, ank.y, ank.z), s * 0.1f, v3(1, 1, 1));
            mtx_trs_euler(fr, v3(0, 0, 0), v3(-r.foot_pitch[i], 0, 0), v3(1, 1, 1));
            float fs = 0.94f + 0.1f * b.limb_w;
            mtx_trs(down, v3(0, -b.ankle_h, 0), 0, v3(fs, fs, fs));
            mtx_mul(fm, ft, fr);
            mtx_mul(fm, fm, down);
            mtx_mul(wsh[i], c.root, fm);
        }
        pair_part(&c, g_pm.limb_pair[LIMB_THIGH][lod], wt, pants, 0.6f);
        if (!far) {
            pair_part(&c, g_pm.limb_pair[LIMB_SHIN][lod], ws, shorts ? skin : pants, 0.6f);
            pair_part(&c, g_pm.shoe_pair[lod], wsh, shoes, 0.6f);
            if (lod < PL_MED) pair_part(&c, g_pm.sole_pair[lod], wsh, rgb(244, 242, 238), 0.6f);
        }
    }

    c.lod = lod;
    // skin and hair after the clothes, with the highlight on up close
    if (lod <= PL_FULL && !s_rec) lean_gloss(true);
    if (lod < PL_MED) {
        V3 n0 = mtx_apply(c.body, v3(0, sy - 0.02f, -0.006f));
        V3 n1 = mtx_apply(c.head, v3(0, -HY * 0.35f, -0.025f));
        Mtx nm;
        mtx_align_len(nm, n0, n1, NECK_LEN, b.limb_w);
        part(&c, g_pm.neck[lod], NULL, nm, skin, 0.3f);
    }
    int fsh = fh_shell(peb_facial_hair(p)), shape = peb_face_shape(p);
    // up close the chin goatee is painted by the face's detail pass instead of the shell
    bool painted_fh = fsh == FHS_CHIN && face_lod <= PL_FULL && !c.sil;
    if (fsh >= 0 && !painted_fh) part(&c, g_pm.fhair[fsh][shape][lod], NULL, c.head, hairt, 0.3f);
    int hs = p->hair % PEB_HAIRS, ht = p->hat % PEB_HATS;
    part(&c, g_pm.nose[!hair_covers_ears(hs)][peb_nose_style(p)][lod], NULL, c.head, skin, 0.3f);
    if (hs) draw_partmesh(&c, &g_pm.hair[hs][hat_covers_hair(ht)][lod], c.head, hairt, &r, 1.0f);
    int gl = peb_glasses(p);
    if ((p->flags & PEB_FLAG_EARRINGS) && !hair_covers_ears(hs) && lod < PL_MED) part(&c, g_pm.earrings[lod], NULL, c.head, WHITE, 0.2f);
    // the face shader sets up its own state; only matte parts after this need the plain prime
    if (lod <= PL_FULL && !s_rec && (gl || ht)) lean_gloss(false);
    if (gl && lod < PL_FAR) {
        // the frames follow the eyes' placement
        FrEyeMetrics em;
        fr_eye_metrics(0, &em);
        Mtx gm, gw;
        float gk = 1 + 0.011f * p->eye_gap / em.ex;
        mtx_trs(gm, v3(0, HY * 0.012f * p->eye_y, 0), 0, v3(gk, 1, 1));
        mtx_mul(gw, c.head, gm);
        part(&c, g_pm.glasses[gl][lod], NULL, gw, WHITE, 0.2f);
    }
    if (ht) {
        Mtx hf, hm;
        hat_fit(hf, ht, hs);
        mtx_mul(hm, c.head, hf);
        GXColor hc = o == OUTFIT_PRISM ? rgb(176, 160, 220) : shirt;
        draw_partmesh(&c, &g_pm.hat[ht][hs != 0][lod], hm, hc, &r, 0.4f);
    }

    if (c.paint_k > 0.02f && lod < PL_FAR) splats(&c, &b, h);
    // the face shader goes last: it replaces the toon setup the lean parts share
    GXColor skin_p = painted(&c, skin, 0.3f);
    if (record(c.head)) return;
    if (c.sil) lean_draw(g_pm.head[shape][lod], c.head, c.sil_col);
    else face_draw_head(p, &r, face_lod, c.head, skin_p, rgba(0, 0, 0, 0));
    if (r.stars > 0 && lod < PL_FAR) dizzy_stars(&c, pose->t);
    g_peb_prof_draw_us += (u32)ticks_to_microsecs(gettime() - pt1);
    {
        // a frame where characters cost a lot gets a line in test runs
        static u32 fr_seen, fr_us, fr_n;
        u32 fr = gfx_frame_count();
        if (fr != fr_seen) {
            if (fr_us > 2500 && test_active()) test_log("pebs: %u us for %u pebs in frame %u", fr_us, fr_n, fr_seen);
            fr_seen = fr; fr_us = 0; fr_n = 0;
        }
        fr_us += (u32)ticks_to_microsecs(gettime() - pt0);
        fr_n++;
    }
    if (inst) {
        update_springs(inst, c.head, dt);
        inst->frame = gfx_frame_count();
        inst->wpos = v3(world[0][3], world[1][3], world[2][3]);
    }
}

// ------------------------------------------------------------------ api: drawing

// safe for anyone on screen: the level of detail follows the peb's size in frame
void peb_draw(const Peb* p, const PebPose* pose, Mtx world) {
    peb_draw_lod(p, pose, world, peb_lod_for(v3(world[0][3], world[1][3], world[2][3])));
}

// lod 0 is explicit full detail; hero detail is only for portraits and close-up sheets
void peb_draw_lod(const Peb* p, const PebPose* pose, Mtx world, int lod) {
    int l = PL_FULL, fl = PL_FULL;
    if (lod <= 0) {
        l = fl = PL_FULL;
    } else if (lod == 1) {
        l = fl = PL_MED;
    } else {
        l = fl = PL_FAR;
    }
    draw_peb(p, pose, world, l, fl, 0);
}

int peb_lod_for(V3 pos) {
    Mtx m;
    mtx_trs(m, pos, 0, v3(1, 1, 1));
    float h = screen_height(NULL, m);
    if (h >= 130) return 0;
    if (h >= 44) return 1;
    return 2;
}

void peb_draw_ex(const Peb* p, const PebPose* pose, Mtx world, int lod, int face_lod, int flags) {
    draw_peb(p, pose, world, lod, face_lod, flags);
}

int peb_solve(const Peb* p, const PebPose* pose, Mtx world, int lod, Mtx* out, int max) {
    s_rec = out;
    s_rec_n = 0;
    s_rec_max = max;
    draw_peb(p, pose, world, lod, lod, DRAW_STATELESS);
    s_rec = NULL;
    return s_rec_n;
}

void peb_portrait(const Peb* p, PebFace face, float x, float y, float w, float h, float t) {
    gfx_inset_begin(x, y, w, h);
    Build b;
    peb_build(p, &b);
    float hy = b.head_y - 0.045f;
    // head-and-shoulders, a slight three-quarter turn
    float aspect = w / maxf(h, 1);
    float fov = 24.0f;
    float span = 0.235f / minf(1.0f, aspect);
    float dist = span / tanf(fov * 0.5f * PI_F / 180.0f);
    Camera cam = {{dist * 0.16f, hy + 0.04f, dist}, {0, hy, 0}, {0, 1, 0}, fov, 0.05f, 20};
    gfx_camera(&cam);
    PebPose pose;
    pose_reset(&pose);
    pose.face = face;
    pose.t = t;
    Mtx m;
    mtx_trs(m, v3(0, 0, 0), 0.22f + 0.06f * sinf(t * 0.7f), v3(1, 1, 1));
    // small avatars and cards don't need full detail or the gloss pass
    int l = h > 200 ? PL_HERO : h > 90 ? PL_FULL : PL_MED;
    draw_peb(p, &pose, m, l, h > 260 ? PL_HERO : l, DRAW_STATELESS | DRAW_BUST);
    gfx_inset_end();
}

// fit sheets: a fixed turn, no sway, a little extra headroom for tall hats
void peb_portrait_yaw(const Peb* p, float x, float y, float w, float h, float yaw) {
    gfx_inset_begin(x, y, w, h);
    Build b;
    peb_build(p, &b);
    float hy = b.head_y - 0.02f;
    float aspect = w / maxf(h, 1), fov = 24.0f;
    float span = 0.27f / minf(1.0f, aspect);
    float dist = span / tanf(fov * 0.5f * PI_F / 180.0f);
    Camera cam = {{0, hy + 0.03f, dist}, {0, hy, 0}, {0, 1, 0}, fov, 0.05f, 20};
    gfx_camera(&cam);
    PebPose pose;
    pose_reset(&pose);
    Mtx m;
    mtx_trs(m, v3(0, 0, 0), yaw, v3(1, 1, 1));
    draw_peb(p, &pose, m, PL_HERO, PL_FULL, DRAW_STATELESS | DRAW_BUST);
    gfx_inset_end();
}

// ------------------------------------------------------------------ init

// boot in slices of a few milliseconds so the splash keeps animating
static void pebs_init_report(void);
static int s_init_phase;
static size_t s_heap0, s_heap1;
bool pebs_init_step(void) {
    if (s_init_phase == 0) { s_heap0 = pi_heap_used(); s_init_phase = 1; }
    if (s_init_phase == 1) {
        if (!pebs_mesh_step()) return false;
        s_heap1 = pi_heap_used();
        s_init_phase = 2;
        return false;
    }
    if (s_init_phase == 2) {
        if (!face_init_step(7000)) return false;
        s_init_phase = 3;
        test_log("pebs: memory meshes %u KB, faces %u KB", (unsigned)((s_heap1 - s_heap0) / 1024),
                 (unsigned)((pi_heap_used() - s_heap1) / 1024));
        compact_release();
        pebs_init_report();
    }
    return true;
}

void pebs_init(void) {
    while (!pebs_init_step()) {}
}

static void pebs_init_report(void) {
    u32 tris[PL_COUNT] = {0};
    for (int l = 0; l < PL_COUNT; l++) {
        tris[l] = g_pm.head[0][l]->ntris + g_pm.neck[l]->ntris + g_pm.shirt[0][0][l]->ntris +
                  g_pm.pants[l]->ntris + g_pm.hair[1][0][l].tint->ntris;
        for (int k = 0; k < LIMB_COUNT; k++) tris[l] += 2 * g_pm.limb[k][l]->ntris;
        tris[l] += 2 * (g_pm.hand[0][l]->ntris + g_pm.shoe[l]->ntris + g_pm.sole[l]->ntris);
    }
    test_log("pebs: typical tris per peb hero=%u full=%u med=%u far=%u", (unsigned)tris[0], (unsigned)tris[1],
             (unsigned)tris[2], (unsigned)tris[3]);
}
