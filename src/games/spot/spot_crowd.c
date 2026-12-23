// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// crowd building (looks, decoys, stages, formations), crowd motion, projection and picking
#include "spot_internal.h"
#include "../../core/test.h"
#include "../../core/world_internal.h"

#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <stdlib.h>

static const char* RULE_NAMES[R_NUM] = {"wanted", "twins", "offbeat", "mood", "lights", "shadow", "speed", "count", "lost", "shuffle", "snapshot"};
static const char* RULE_TITLES[R_NUM] = {"Find the Face", "Double Take", "Off Beat", "Group Photo", "Lights Out",
                                         "Silhouette", "Pace Setter", "Head Count", "Lost & Found", "Keep Track", "Snapshot"};
static const u32 RULE_COLORS[R_NUM] = {0xe8774a, 0xd9557a, 0x2fa39a, 0xe0a526, 0x5b6fd8,
                                       0x8c64c8, 0xe0563f, 0x3e9e62, 0xb98545, 0x3d86d6, 0x29b6ec};
static const int VENUE_SPOT[V_NUM] = {SPOT_BEACH, SPOT_PLAZA, SPOT_PIER_END, SPOT_HILLTOP, SPOT_BAY};
static const float VENUE_R[V_NUM] = {11.0f, 13.0f, 4.6f, 5.6f, 18.0f};

static int mini(int a, int b) { return a < b ? a : b; }

const char* spot_rule_name(RuleId r) { return RULE_NAMES[r % R_NUM]; }
const char* spot_rule_title(RuleId r) { return RULE_TITLES[r % R_NUM]; }
GXColor spot_rule_color(RuleId r) { return hexc(RULE_COLORS[r % R_NUM]); }

// ---------------------------------------------------------------- looks

static float color_dist(GXColor a, GXColor b) {
    float dr = (float)a.r - b.r, dg = (float)a.g - b.g, db = (float)a.b - b.b;
    return sqrtf(0.30f * dr * dr + 0.59f * dg * dg + 0.11f * db * db) + 0.25f * (fabsf(dr) + fabsf(db)) * 0.5f;
}

extern const GXColor PEB_HAIR_RGB[PEB_HAIR_COLORS];   // the characters' own table (pebs.c)

static float outfit_dist(u8 a, u8 b) {
    if (a == b) return 0;
    Peb pa, pb;
    memset(&pa, 0, sizeof pa);
    memset(&pb, 0, sizeof pb);
    pa.outfit = a;
    pb.outfit = b;
    return color_dist(peb_favorite_color(&pa), peb_favorite_color(&pb));
}

// hairstyles by what is left of them across a crowd on a tv: short, crew, side part and buzz are
// one round head of hair, whatever the menus call them
enum { CUT_NONE, CUT_SHORT, CUT_BOB, CUT_LONG, CUT_CURLS, CUT_AFRO, CUT_BUN, CUT_SPIKES, CUT_MOHAWK, CUT_FLATTOP, CUT_PIGTAILS };
static const u8 CUT[PEB_HAIRS] = {CUT_NONE, CUT_SHORT, CUT_BOB, CUT_SHORT, CUT_SHORT, CUT_LONG, CUT_BUN, CUT_CURLS, CUT_SPIKES, CUT_MOHAWK,
                                  CUT_SHORT, CUT_SHORT, CUT_SHORT, CUT_LONG, CUT_SHORT, CUT_AFRO, CUT_SHORT, CUT_SHORT, CUT_CURLS, CUT_BOB,
                                  CUT_LONG, CUT_FLATTOP, CUT_SHORT, CUT_PIGTAILS};
static int cut_of(const Peb* p) { return CUT[p->hair % PEB_HAIRS]; }
static float cut_dist(int a, int b) {
    if (a == b) return 0;
    int lo = a < b ? a : b, hi = a < b ? b : a;
    return (lo == CUT_SHORT && hi == CUT_BOB) || (lo == CUT_CURLS && hi == CUT_AFRO) ? 0.6f : 1.0f;
}

// a hat presses everything flat but the hair that hangs below it
static bool hat_covers(int hat) { return hat == 1 || hat == 2 || hat == 3 || hat == 8 || hat == 9; }

// the outline alone: a bald head, a crop and a bob are the same round shape, a headband has none
static int shape_hair(const Peb* p) {
    int c = cut_of(p);
    if (c == CUT_SHORT || c == CUT_BOB) return CUT_NONE;
    return hat_covers(p->hat) && c != CUT_LONG && c != CUT_PIGTAILS ? CUT_NONE : c;
}
static int shape_hat(const Peb* p) { return p->hat == 4 || p->hat == 6 ? 0 : p->hat; }
bool spot_shape_distinct(const Peb* p) { return shape_hat(p) || shape_hair(p) != CUT_NONE; }

// how different two pebs look, ~1.0 = one clearly visible difference. the mode says what the
// player can compare: a head-and-shoulders portrait, a head alone (swimmers' clothes are under the
// water), a dark shape, or two full bodies
float spot_look_diff(const Peb* a, const Peb* b, DiffMode mode) {
    float d = 0;
    if (mode == DIFF_SHAPE) return (shape_hat(a) != shape_hat(b) ? 1.0f : 0.0f) + (shape_hair(a) != shape_hair(b) ? 1.0f : 0.0f);
    bool under = hat_covers(a->hat) && hat_covers(b->hat);
    if (a->hat != b->hat) d += 1.0f;
    int ca = cut_of(a), cb = cut_of(b);
    if (ca != cb) d += !under ? cut_dist(ca, cb) : (ca == CUT_LONG) != (cb == CUT_LONG) ? 0.6f : (ca == CUT_NONE) != (cb == CUT_NONE) ? 0.4f : 0.2f;
    else if (a->hair != b->hair) d += 0.2f;
    if (a->hair && b->hair) d += (under ? 0.4f : 0.8f) * smoothstep(25, 70, color_dist(PEB_HAIR_RGB[a->hair_color % PEB_HAIR_COLORS], PEB_HAIR_RGB[b->hair_color % PEB_HAIR_COLORS]));
    float od = mode == DIFF_HEAD ? 0 : outfit_dist(a->outfit, b->outfit);
    d += od >= 60 ? 1.0f : od >= 35 ? 0.5f : 0.0f;
    if (abs((int)a->skin - (int)b->skin) >= 3) d += 0.5f;
    if ((a->extra ^ b->extra) & PEB_EXTRA_GLASSES) d += 0.4f;
#ifdef PEB_EXTRA_BEARD
    if ((a->extra ^ b->extra) & PEB_EXTRA_BEARD) d += 0.6f;
    if ((a->extra ^ b->extra) & PEB_EXTRA_MUSTACHE) d += 0.3f;
#endif
    d += 0.1f * ((a->eyes != b->eyes) + (a->brows != b->brows) + (a->mouth != b->mouth));
    if (mode == DIFF_CROWD) {
        int dh = abs((int)a->height - (int)b->height), dw = abs((int)a->width - (int)b->width);
        d += dh >= 56 ? 0.8f : dh >= 32 ? 0.3f : 0.0f;
        d += dw >= 56 ? 0.5f : 0.0f;
        if (a->body != b->body) d += 0.5f;
    }
    return d;
}

// resort wear only: caps, beanies, sun hats, headbands, headphones. no party hats or crowns
static const u8 HAT_OK[] = {1, 2, 3, 4, 7};
static u8 hat_pick(Rng* rng) { return HAT_OK[rng_int(rng, ARRAY_LEN(HAT_OK))]; }
// a cap, a beanie or a sun hat: what everybody calls a hat. a headband or headphones would make
// "how many hats?" a matter of opinion
static u8 real_hat(Rng* rng) { return 1 + rng_int(rng, 3); }
static bool hat_ok(u8 h) {
    for (int i = 0; i < ARRAY_LEN(HAT_OK); i++)
        if (HAT_OK[i] == h) return true;
    return h == 0;
}
static u8 plain_outfit(Rng* rng) { return rng_int(rng, PEB_OUTFITS - 2); }

// keep a grown-up resort crowd: no novelty headwear or shiny unlock outfits
static void tame(Peb* p, Rng* rng) {
    if (!hat_ok(p->hat)) p->hat = rng_f(rng) < 0.5f ? 0 : hat_pick(rng);
    if (p->outfit >= PEB_OUTFITS - 2) p->outfit = plain_outfit(rng);
}

static void look_random(Peb* p, Rng* rng, float hat_p) {
    peb_random(p, rng_u32(rng));
    p->hat = rng_f(rng) < hat_p ? hat_pick(rng) : 0;
    if (p->hair == 0 && rng_f(rng) < 0.6f) p->hair = 1 + rng_int(rng, PEB_HAIRS - 1);
    tame(p, rng);
}

static int s_cast[64], s_cast_n, s_cast_i;

static void cast_reset(Rng* rng) {
    s_cast_n = peb_sample_count() < 64 ? peb_sample_count() : 64;
    for (int i = 0; i < s_cast_n; i++) s_cast[i] = i;
    for (int i = s_cast_n - 1; i > 0; i--) {
        int j = rng_int(rng, i + 1);
        int t = s_cast[i]; s_cast[i] = s_cast[j]; s_cast[j] = t;
    }
    s_cast_i = 0;
}

static void look_cast(Peb* p, Rng* rng) {
    if (s_cast_n <= 0) { look_random(p, rng, 0.45f); return; }
    *p = *peb_sample(s_cast[s_cast_i++ % s_cast_n]);
    tame(p, rng);
}

// a believable guest: the next unused member of the sample cast, then variations on them
// (new outfit, hair colour, maybe a hat) once the cast runs out
static void look_crowd(Peb* p, Rng* rng, float hat_p) {
    if (s_cast_n <= 0) { look_random(p, rng, hat_p); return; }
    if (s_cast_i < s_cast_n) {
        *p = *peb_sample(s_cast[s_cast_i++]);
    } else {
        *p = *peb_sample(s_cast[rng_int(rng, s_cast_n)]);
        p->outfit = plain_outfit(rng);
        if (p->hair) p->hair_color = rng_int(rng, PEB_HAIR_COLORS);
        p->hat = rng_f(rng) < hat_p ? hat_pick(rng) : 0;
        p->skin = (p->skin + rng_int(rng, 3)) % PEB_SKINS;
        p->height = (u8)clampi(p->height + rng_int(rng, 61) - 30, 40, 230);
        snprintf(p->name, sizeof p->name, "%s", peb_random_name(rng_u32(rng)));
    }
    tame(p, rng);
}

static u8 far_outfit(u8 from, Rng* rng, float min_d) {
    for (int k = 0; k < 40; k++) {
        u8 o = rng_int(rng, PEB_OUTFITS - 2);
        if (outfit_dist(o, from) >= min_d) return o;
    }
    return (from + PEB_OUTFITS / 2) % (PEB_OUTFITS - 2);
}

// one visible mutation; portrait/shape modes never use body-only features
static void mutate(Peb* p, DiffMode mode, Rng* rng) {
    int f;
    if (mode == DIFF_SHAPE) f = rng_int(rng, p->hat ? 3 : 5) < 3 ? 1 : 2;
    else {
        static const u8 w[] = {0, 0, 0, 1, 1, 1, 2, 2, 3, 3, 4};
        f = w[rng_int(rng, ARRAY_LEN(w))];
    }
    switch (f) {
        case 0: p->outfit = far_outfit(p->outfit, rng, 60); break;
        case 1: {
            u8 h = p->hat;
            for (int k = 0; k < 8 && h == p->hat; k++) h = rng_f(rng) < 0.25f ? 0 : hat_pick(rng);
            p->hat = h == p->hat ? (p->hat ? 0 : hat_pick(rng)) : h;
            break;
        }
        case 2: {
            // a different cut, not a different name for the same one
            int was = cut_of(p);
            for (int k = 0; k < 12 && (cut_of(p) == was || (hat_covers(p->hat) && (cut_of(p) == CUT_LONG) == (was == CUT_LONG))); k++) p->hair = rng_int(rng, PEB_HAIRS);
            break;
        }
        case 3: {
            if (!p->hair) p->hair = 1 + rng_int(rng, PEB_HAIRS - 1);
            GXColor was = PEB_HAIR_RGB[p->hair_color % PEB_HAIR_COLORS];
            for (int k = 0; k < 12 && color_dist(was, PEB_HAIR_RGB[p->hair_color % PEB_HAIR_COLORS]) < 70; k++) p->hair_color = rng_int(rng, PEB_HAIR_COLORS);
            break;
        }
        default: p->skin = (p->skin + 3 + rng_int(rng, 3)) % PEB_SKINS; break;
    }
}

// a decoy that looks like the target except for 1-2 clearly visible things
static void near_decoy(Peb* out, const Peb* target, DiffMode mode, int muts, Rng* rng) {
    for (int tries = 0; tries < 30; tries++) {
        *out = *target;
        snprintf(out->name, sizeof out->name, "%s", peb_random_name(rng_u32(rng)));
        for (int k = 0; k < muts; k++) mutate(out, mode, rng);
        float d = spot_look_diff(out, target, mode);
        if (d >= 1.0f && d < 2.6f) return;
    }
    out->hat = shape_hat(target) ? 0 : real_hat(rng);
    out->outfit = far_outfit(target->outfit, rng, 60);
}

static void random_decoy(Peb* out, const Peb* target, DiffMode mode, Rng* rng) {
    for (int tries = 0; tries < 30; tries++) {
        look_crowd(out, rng, 0.45f);
        if (!target || spot_look_diff(out, target, mode) >= 1.6f) return;
    }
    out->hat = shape_hat(target) ? 0 : real_hat(rng);
    out->outfit = far_outfit(target->outfit, rng, 60);
}

// ---------------------------------------------------------------- stage

static V3 s_bounds[200];
static int s_nb;
static const Round* s_round;
static float s_lane[2];
static int s_nlanes;

// feet height at a point: water in the bay, the deck on the pier, terrain elsewhere
static float ground_at(const Round* r, float x, float z) {
    if (r->venue == V_BAY) return r->sea_y;
    if (r->venue == V_PIER) return r->spot_c.y;
    float dx = x - r->spot_c.x, dz = z - r->spot_c.z;
    if (dx * dx + dz * dz < r->R * r->R) return r->spot_c.y;
    return world_island_height(x, z);
}
static V3 s_taken[SPOT_MAX + 24];
static float s_taken_r[SPOT_MAX + 24];
static int s_ntaken;

static void bound(V3 p, float h) {
    if (s_nb + 2 > ARRAY_LEN(s_bounds)) return;
    s_bounds[s_nb++] = p;
    s_bounds[s_nb++] = v3(p.x, p.y + h, p.z);
}

static void bound_disc(V3 c, float r, int n) {
    for (int i = 0; i < n; i++) {
        float a = TAU_F * i / n;
        bound(v3(c.x + cosf(a) * r, c.y, c.z + sinf(a) * r), 1.25f);
    }
}

static void take(V3 p, float r) {
    if (s_ntaken >= ARRAY_LEN(s_taken)) return;
    s_taken[s_ntaken] = p;
    s_taken_r[s_ntaken++] = r;
}

static bool free_at(V3 p, float d) {
    for (int i = 0; i < s_ntaken; i++)
        if (v3_dist_xz(p, s_taken[i]) < d + s_taken_r[i]) return false;
    return true;
}

static V3 scatter(Rng* rng, V3 c, float rmin, float rmax, float mind) {
    V3 p = c;
    for (int tries = 0; tries < 150; tries++) {
        float a = rng_range(rng, 0, TAU_F);
        float u = rng_range(rng, (rmin * rmin) / (rmax * rmax), 1.0f);
        float rr = sqrtf(u) * rmax;
        p = v3(c.x + cosf(a) * rr, c.y, c.z + sinf(a) * rr);
        float d = tries < 50 ? mind : tries < 100 ? mind * 0.88f : mind * 0.74f;
        bool lane_hit = false;
        for (int l = 0; l < s_nlanes && tries < 120; l++) lane_hit |= fabsf(rr - s_lane[l]) < 0.7f;
        if (!lane_hit && free_at(p, d)) break;
    }
    take(p, 0);
    if (s_round) p.y = ground_at(s_round, p.x, p.z);
    return p;
}

// candidate spots on a jittered hex lattice inside a ring, shuffled. O(n), no dart throwing

static int hex_fill(V3 c, float inner, float ax, float az, float yaw, float sp, Rng* rng, V3* out, int max) {
    int nc = 0;
    V3 fwd = v3(sinf(yaw), 0, cosf(yaw)), right = v3(fwd.z, 0, -fwd.x);
    for (int row = -16; row <= 16 && nc < max; row++)
        for (int col = -16; col <= 16 && nc < max; col++) {
            float x = (col + (row & 1) * 0.5f) * sp, z = row * sp * 0.866f;
            if ((x * x) / (ax * ax) + (z * z) / (az * az) > 1.0f) continue;
            if (sqrtf(x * x + z * z) < inner + 0.3f) continue;
            float re = sqrtf(x * x + (z / s_round->ring_k) * (z / s_round->ring_k));
            bool lane_hit = false;
            for (int l = 0; l < s_nlanes; l++) lane_hit |= fabsf(re - s_lane[l]) < 0.65f;
            if (lane_hit) continue;
            float jx = rng_range(rng, -0.18f, 0.18f) * sp, jz = rng_range(rng, -0.18f, 0.18f) * sp;
            V3 p = v3_add(c, v3_add(v3_scale(right, x + jx), v3_scale(fwd, z + jz)));
            out[nc++] = v3(p.x, c.y, p.z);
        }
    for (int i = nc - 1; i > 0; i--) {
        int j = rng_int(rng, i + 1);
        V3 t = out[i]; out[i] = out[j]; out[j] = t;
    }
    return nc;
}

static V3 hex_take(Rng* rng, const V3* cand, int nc, int* ci, V3 c, float inner, float area, float mind) {
    while (*ci < nc && !free_at(cand[*ci], mind * 0.8f)) (*ci)++;
    if (*ci < nc) {
        V3 p = cand[(*ci)++];
        take(p, 0);
        if (s_round) p.y = ground_at(s_round, p.x, p.z);
        return p;
    }
    return scatter(rng, c, inner, area, mind);
}

static void bound_ellipse(V3 c, float ax, float az, float yaw, float h, int n) {
    V3 fwd = v3(sinf(yaw), 0, cosf(yaw)), right = v3(fwd.z, 0, -fwd.x);
    for (int i = 0; i < n; i++) {
        float a = TAU_F * i / n;
        bound(v3_add(c, v3_add(v3_scale(right, cosf(a) * ax), v3_scale(fwd, sinf(a) * az))), h);
    }
}



static V3 cam_eye(V3 target, float yaw, float pitch, float dist) {
    return v3(target.x + sinf(yaw) * cosf(pitch) * dist, target.y + sinf(pitch) * dist,
              target.z + cosf(yaw) * cosf(pitch) * dist);
}

static bool los_clear(V3 eye, V3 target) {
    for (int k = 0; k <= 16; k++) {
        V3 p = v3_lerp(eye, target, k / 16.0f);
        if (k < 14 && world_island_height(p.x, p.z) > p.y - 0.8f) return false;
    }
    return eye.y > 1.0f;
}

// prefer the wanted yaw but rotate away from hills that would block the view
static float clear_yaw(V3 target, float yaw, float pitch, float dist) {
    for (int k = 0; k < 12; k++) {
        float off = (k + 1) / 2 * 0.45f * ((k & 1) ? -1 : 1);
        float y = yaw + off;
        if (los_clear(cam_eye(target, y, pitch, dist), target)) return y;
    }
    return yaw;
}

static VenueId pick_venue(RuleId rule, int n, int last, Rng* rng) {
    VenueId o[6];
    int k = 0;
    switch (rule) {
        case R_WANTED: o[k++] = V_BEACH; o[k++] = V_PLAZA; o[k++] = V_BAY; if (n <= 22) o[k++] = V_PIER; if (n <= 16) o[k++] = V_HILL; break;
        case R_TWINS: o[k++] = V_BEACH; o[k++] = V_PLAZA; o[k++] = V_BAY; if (n <= 22) o[k++] = V_PIER; break;
        case R_OFFBEAT: o[k++] = V_PLAZA; o[k++] = V_BEACH; if (n <= 16) o[k++] = V_HILL; break;
        case R_MOOD: o[k++] = V_PLAZA; o[k++] = V_BEACH; if (n <= 18) o[k++] = V_PIER; if (n <= 16) o[k++] = V_HILL; break;
        case R_LIGHTS: o[k++] = V_BEACH; o[k++] = V_PLAZA; if (n <= 22) o[k++] = V_PIER; break;
        case R_SHADOW: o[k++] = V_BEACH; o[k++] = V_PLAZA; if (n <= 16) o[k++] = V_HILL; break;
        case R_SPEED: o[k++] = V_BEACH; o[k++] = V_PLAZA; break;
        case R_COUNT: o[k++] = V_PLAZA; o[k++] = V_BEACH; if (n <= 18) o[k++] = V_PIER; break;
        case R_LOST: o[k++] = V_PLAZA; o[k++] = V_BEACH; if (n <= 22) o[k++] = V_PIER; break;
        case R_SHUFFLE: o[k++] = V_PLAZA; o[k++] = V_PIER; o[k++] = V_HILL; o[k++] = V_BEACH; break;
        default: o[k++] = V_PLAZA; break;
    }
    int i = rng_int(rng, k);
    if ((int)o[i] == last && k > 1) i = (i + 1 + rng_int(rng, k - 1)) % k;
    return o[i];
}

static TimeOfDay pick_time(RuleId rule, Rng* rng) {
    if (rule == R_LIGHTS) return TIME_NIGHT;
    if (rule == R_SHADOW) return TIME_SUNSET;
    static const TimeOfDay soft[] = {TIME_MORNING, TIME_DAY, TIME_DAY, TIME_DAY, TIME_GOLDEN, TIME_GOLDEN};
    if (rule == R_MOOD || rule == R_LOST || rule == R_COUNT) return soft[rng_int(rng, 4)];
    static const TimeOfDay all[] = {TIME_MORNING, TIME_DAY, TIME_DAY, TIME_DAY, TIME_GOLDEN, TIME_GOLDEN, TIME_SUNSET};
    return all[rng_int(rng, ARRAY_LEN(all))];
}

// ---------------------------------------------------------------- formations

static float face_cam(V3 p, float cam_yaw) {
    (void)p;
    return cam_yaw;
}

static void member_init(Member* mb, const Peb* look, V3 pos, float yaw, Behavior b) {
    memset(mb, 0, sizeof *mb);
    mb->look = *look;
    pose_reset(&mb->pose);
    mb->pos = mb->home = mb->goal = pos;
    mb->yaw = mb->turn_to = yaw;
    mb->beh = b;
    mb->pickable = true;
    mb->lod = 2;
    mb->base_anim = PEB_IDLE;
    mb->base_face = FACE_AUTO;
}

// a living crowd: idlers, wanderers, ring walkers, swimmers, carousel riders
static void layout_crowd(Round* r, Member* m, Rng* rng, Peb* looks) {
    int n = r->n;
    float mind = r->venue == V_BAY ? 1.25f : 0.95f;
    float area = clampf(sqrtf(n * (r->venue == V_BAY ? 2.0f : 1.45f) / PI_F) + 0.5f, 2.4f, r->R);
    // the crowd spreads wider than it is deep so it fills a 16:9 frame
    float ax = area * 1.3f, az = area * 0.78f;
    int idx = 0;
    float my = r->motion;
    if (r->venue == V_BEACH && r->has_sea) {
        float sd = 0;
        for (float s = 1; s < 40; s += 0.5f)
            if (world_island_height(r->c.x + r->sea_dir.x * s, r->c.z + r->sea_dir.z * s) < -0.4f) { sd = s; break; }
        // stand the crowd a step from the waterline so swimmers sit right behind it
        float shift = clampf(sd - area - 1.2f, 0, maxf(0, r->R - area));
        r->c = v3_add(r->c, v3_scale(r->sea_dir, shift));
        r->c.y = ground_at(r, r->c.x, r->c.z);
        r->ground = r->c.y;
    }
    V3 c = r->c;

    if (r->venue == V_BAY) {
        // floating party: tubes and swimmers at sea level
        static V3 bc[160];
        int bn = hex_fill(c, 0, ax, az, r->cam_yaw, 1.42f, rng, bc, ARRAY_LEN(bc)), bi = 0;
        for (; idx < n; idx++) {
            V3 p = hex_take(rng, bc, bn, &bi, c, 0, area, mind);
            p.y = r->sea_y;
            // clothes under the water cannot be compared, so nobody swims while a pair is hunted
            bool swim = r->rule != R_TWINS && rng_f(rng) < 0.25f + 0.45f * my;
            member_init(&m[idx], &looks[idx], p, face_cam(p, r->cam_yaw) + rng_range(rng, -0.7f, 0.7f), swim ? B_SWIM : B_TUBE);
            m[idx].rad = swim ? rng_range(rng, 0.3f, 0.6f + 0.4f * my) : 0.15f;
            m[idx].ang = rng_range(rng, 0, TAU_F);
            m[idx].angv = (rng_f(rng) < 0.5f ? -1 : 1) * rng_range(rng, 0.25f, 0.5f + 0.4f * my);
            m[idx].phase = rng_range(rng, 0, TAU_F);
        }
        bound_ellipse(c, ax + 0.7f, az + 0.7f, r->cam_yaw, 1.0f, 20);
        r->area_x = ax;
        r->area_z = az;
        return;
    }

    // carousel at the plaza for big lively crowds
    if (r->venue == V_PLAZA && n >= 18 && my > 0.3f && r->rule != R_COUNT && r->rule != R_SNAP && r->rule != R_SHADOW && rng_f(rng) < 0.75f) {
        r->carousel = true;
        r->carousel_w = 0.32f + 0.25f * my;
        take(c, 3.4f);
        r->ground = ground_at(r, c.x, c.z);
        // eight horses; a smaller crowd leaves two of them, opposite each other, free
        for (int k = 0; k < HORSES && idx < n; k++) {
            if (n < 30 && k % 4 == 3) continue;
            member_init(&m[idx], &looks[idx], c, 0, B_RIDE);
            m[idx].slot = k;
            idx++;
        }
        bound_disc(c, 3.6f, 12);
        area = maxf(area, sqrtf(3.6f * 3.6f + (n - idx) * 1.45f / PI_F) + 0.4f);
        ax = area * 1.18f;
        az = area * 0.9f;
        r->ring_k = 0.92f;   // near enough round to pass clear of the platform
    }

    // swimmers in the shallows when the sea is close to the beach clearing
    if (r->venue == V_BEACH && r->has_sea && my > 0.25f && r->rule == R_WANTED) {
        int sw = mini((int)(n * (0.08f + 0.12f * my)), 6);
        V3 sc;
        float sd = 0;
        for (float s = 2; s < 40; s += 0.5f)
            if (world_island_height(c.x + r->sea_dir.x * s, c.z + r->sea_dir.z * s) < -0.4f) { sd = s; break; }
        if (sd > 0 && sd < area + 3.0f) {
            sc = v3(c.x + r->sea_dir.x * (sd + 1.3f), r->sea_y, c.z + r->sea_dir.z * (sd + 1.3f));
            for (int k = 0; k < sw && idx < n; k++, idx++) {
                V3 p = scatter(rng, sc, 0, 1.8f, 1.25f);
                p.y = r->sea_y;
                member_init(&m[idx], &looks[idx], p, face_cam(p, r->cam_yaw), B_SWIM);
                m[idx].rad = rng_range(rng, 0.3f, 0.9f);
                m[idx].ang = rng_range(rng, 0, TAU_F);
                m[idx].angv = (rng_f(rng) < 0.5f ? -1 : 1) * rng_range(rng, 0.3f, 0.6f);
                m[idx].phase = rng_range(rng, 0, TAU_F);
            }
            bound_disc(sc, 2.3f, 10);
        }
    }

    // ring walkers: two lanes in opposite directions around the edge of the crowd
    int rest = n - idx;
    int ring_n = (my > 0.45f && rest >= 14) ? (int)(rest * (0.15f + 0.3f * (my - 0.45f))) : 0;
    if (ring_n > 0 && area > 3.2f) {
        float rr0 = maxf(ax * 0.52f, r->carousel ? 4.0f : 1.8f), rr1 = ax - 0.25f;
        s_lane[0] = rr0;
        s_lane[1] = rr1;
        s_nlanes = 2;
        int n0 = (ring_n + 1) / 2, n1 = ring_n - n0;
        for (int lane = 0; lane < 2; lane++) {
            int cnt = lane ? n1 : n0;
            float rr = lane ? rr1 : rr0;
            float a0 = rng_range(rng, 0, TAU_F);
            // one pace per lane: a faster walker would have to pass through the one in front
            float sp = rng_range(rng, 0.8f, 1.0f + 0.3f * my);
            for (int k = 0; k < cnt && idx < n; k++, idx++) {
                float a = a0 + TAU_F * k / cnt + rng_range(rng, -0.1f, 0.1f);
                V3 fw = v3(sinf(r->cam_yaw), 0, cosf(r->cam_yaw)), rt = v3(fw.z, 0, -fw.x);
                float gx = c.x + rt.x * cosf(a) * rr + fw.x * sinf(a) * rr * r->ring_k;
                float gz = c.z + rt.z * cosf(a) * rr + fw.z * sinf(a) * rr * r->ring_k;
                member_init(&m[idx], &looks[idx], v3(gx, ground_at(r, gx, gz), gz), 0, B_RING);
                m[idx].home = c;
                m[idx].rad = rr;
                m[idx].ang = a;
                m[idx].angv = (lane ? -1.0f : 1.0f) * sp / rr;
                m[idx].spd = sp;
            }
        }
    }

    // everyone else: idlers, sitters and wanderers on a jittered hex lattice (cheap and even)
    float inner = r->carousel ? 3.6f : 0.0f;
    static V3 cand[160];
    int nc = hex_fill(c, inner, ax, az, r->cam_yaw, 1.2f, rng, cand, ARRAY_LEN(cand));
    // nearest-to-centre first keeps the crowd compact when there are more slots than guests
    int ci = 0;
    for (; idx < n; idx++) {
        V3 p = hex_take(rng, cand, nc, &ci, c, inner, area, mind);
        float u = rng_f(rng);
        Behavior b = u < my * 0.75f ? B_MILL : (u > 0.9f && r->rule != R_COUNT) ? B_SIT : B_IDLE;
        if (r->venue == V_PIER && u > 0.78f) b = B_SIT;
        float yaw = face_cam(p, r->cam_yaw) + rng_range(rng, -0.6f, 0.6f);
        member_init(&m[idx], &looks[idx], p, yaw, b);
        m[idx].home = p;
        m[idx].rad = 0.7f + 1.0f * my;
        m[idx].spd = rng_range(rng, 0.65f, 0.95f + 0.4f * my);
        m[idx].wait = rng_range(rng, 0.2f, 2.5f);
        m[idx].fidget = rng_range(rng, 0.5f, 5.0f);
        m[idx].phase = rng_range(rng, 0, TAU_F);
    }
    float deep = s_nlanes ? maxf(az, s_lane[1] * r->ring_k) : az;
    bound_ellipse(c, ax + 0.35f, deep + 0.35f, r->cam_yaw, 1.25f, 24);
    r->area_x = ax;
    r->area_z = az;
    if (r->venue == V_BEACH && r->rule != R_COUNT && r->rule != R_SPEED) r->towels = true;
}

// dancers in tidy rows facing the camera, every other row half a tile over so nobody is covered
static void layout_dance(Round* r, Member* m, Peb* looks) {
    int n = r->n, cols = (int)ceilf(sqrtf(n * 1.4f)), rows = (n + cols - 1) / cols;
    V3 fwd = v3(sinf(r->cam_yaw), 0, cosf(r->cam_yaw)), right = v3(fwd.z, 0, -fwd.x);
    r->dance_floor = true;
    r->dance_cols = cols + 1;
    r->dance_rows = rows;
    for (int i = 0; i < n; i++) {
        int row = i / cols, col = i % cols, in_row = row == rows - 1 ? n - row * cols : cols;
        float x = (col - (in_row - 1) * 0.5f + ((row & 1) ? 0.5f : 0.0f) - 0.25f) * DANCE_SP;
        float z = ((rows - 1) * 0.5f - row) * DANCE_SP;
        V3 p = v3_add(r->c, v3_add(v3_scale(right, x), v3_scale(fwd, z)));
        p.y = r->ground + 0.07f;   // the floor is a low stage
        member_init(&m[i], &looks[i], p, r->cam_yaw, B_DANCE);
        bound(p, 1.6f);
    }
    // the floor has its corners in the picture too
    for (int k = 0; k < 4; k++)
        bound(v3_add(r->c, v3_add(v3_scale(right, (k & 1 ? 0.5f : -0.5f) * r->dance_cols * DANCE_SP), v3_scale(fwd, (k & 2 ? 0.5f : -0.5f) * rows * DANCE_SP))), 0.1f);
}

// group photo: staggered rows facing the camera so every face is readable (say cheese!)
static void layout_photo(Round* r, Member* m, Peb* looks, Rng* rng) {
    int n = r->n;
    int rows = n <= 8 ? 2 : n <= 18 ? 3 : 4;
    int per = (n + rows - 1) / rows;
    float sx = 1.02f, sz = 0.95f;
    r->photo_rows = rows;
    r->row_d = sz;
    V3 fwd = v3(sinf(r->cam_yaw), 0, cosf(r->cam_yaw));
    V3 right = v3(fwd.z, 0, -fwd.x);
    for (int i = 0; i < n; i++) {
        int row = i / per, col = i % per;
        int in_row = row == rows - 1 ? n - row * per : per;
        float x = (col - (in_row - 1) * 0.5f) * sx + ((row & 1) ? sx * 0.5f : 0);
        float z = ((rows - 1) * 0.5f - row) * sz;
        // rows stand on risers, like a real group photo
        V3 p = v3_add(r->c, v3_add(v3_scale(right, x), v3_scale(fwd, z)));
        p.y = r->ground + row * 0.36f;
        if (col == 0) {
            r->row_c[row] = v3_add(r->c, v3_scale(fwd, z));
            r->row_c[row].y = r->ground;
            r->row_w[row] = in_row * sx + 0.9f;
        }
        float yaw = r->cam_yaw + rng_range(rng, -0.25f, 0.25f) - x * 0.04f;
        member_init(&m[i], &looks[i], p, yaw, B_IDLE);
        m[i].fidget = rng_range(rng, 1.0f, 6.0f);
        m[i].phase = rng_range(rng, 0, TAU_F);
        bound(p, 1.5f);
    }
}

static float track_len(float lane) { return 4 * TRACK_L + TAU_F * (TRACK_R + lane); }

// a point on the loop: s runs 0..1 round the middle lane, lane is the sideways offset from it
V3 spot_track_point(const Round* r, float s, float lane, float* yaw) {
    V3 fwd = v3(sinf(r->track_yaw), 0, cosf(r->track_yaw)), right = v3(fwd.z, 0, -fwd.x);
    float d = (s - floorf(s)) * track_len(0), bend = PI_F * TRACK_R, rr = TRACK_R + lane, x, z, tx, tz;
    if (d < 2 * TRACK_L) { x = -TRACK_L + d; z = rr; tx = 1; tz = 0; }
    else if (d < 2 * TRACK_L + bend) {
        float a = (d - 2 * TRACK_L) / TRACK_R;
        x = TRACK_L + sinf(a) * rr; z = cosf(a) * rr; tx = cosf(a); tz = -sinf(a);
    } else if (d < 4 * TRACK_L + bend) { x = TRACK_L - (d - 2 * TRACK_L - bend); z = -rr; tx = -1; tz = 0; }
    else {
        float a = (d - 4 * TRACK_L - bend) / TRACK_R;
        x = -TRACK_L - sinf(a) * rr; z = -cosf(a) * rr; tx = -cosf(a); tz = sinf(a);
    }
    V3 tan = v3_add(v3_scale(right, tx), v3_scale(fwd, tz));
    *yaw = atan2f(tan.x, tan.z);
    return v3_add(r->c, v3_add(v3_scale(right, x), v3_scale(fwd, z)));
}

// runners on the loop, seen broadside (quick feet). a pace is measured along the middle lane whatever
// lane someone is in, so whoever laps fastest is the fastest
static void layout_track(Round* r, Member* m, Peb* looks, Rng* rng) {
    int n = r->n;
    r->track_yaw = r->cam_yaw;
    float margin = lerpf(1.5f, 1.16f, r->diff);
    // distinct base speeds, then the fastest gets a clear margin over the runner-up
    float base[SPOT_MAX];
    for (int i = 0; i < n; i++) base[i] = 2.2f + 1.2f * (i / (float)maxf(1, n - 1)) + rng_range(rng, -0.05f, 0.05f);
    for (int i = n - 1; i > 0; i--) {
        int j = rng_int(rng, i + 1);
        float t = base[i]; base[i] = base[j]; base[j] = t;
    }
    float top = 0;
    for (int i = 0; i < n; i++)
        if (i != r->target) top = maxf(top, base[i]);
    base[r->target] = top * margin;
    int grid[SPOT_MAX];
    for (int i = 0; i < n; i++) grid[i] = i;
    for (int i = n - 1; i > 0; i--) {
        int j = rng_int(rng, i + 1);
        int t = grid[i]; grid[i] = grid[j]; grid[j] = t;
    }
    // the easy ones set off together from the line in rows of three; later the field is already strung out
    bool staggered = r->diff > 0.35f;
    float start = rng_range(rng, 0, 1), row = 1.15f / track_len(0);   // metres to laps
    for (int i = 0; i < n; i++) {
        member_init(&m[i], &looks[i], r->c, 0, B_RUN);
        m[i].spd = base[i];
        m[i].rad = m[i].lane = ((grid[i] % 3) - 1) * TRACK_LANE;
        m[i].ang = staggered ? start + (grid[i] + rng_range(rng, -0.25f, 0.25f)) / n : 0.083f - (grid[i] / 3) * row;
        m[i].phase = rng_range(rng, 0, TAU_F);
    }
    // rank by speed for the cpu model and the logs
    for (int i = 0; i < n; i++) r->rank[i] = i;
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++)
            if (m[r->rank[j]].spd > m[r->rank[i]].spd) { int t = r->rank[i]; r->rank[i] = r->rank[j]; r->rank[j] = t; }
    float yaw;
    for (int k = 0; k < 24; k++) bound(spot_track_point(r, k / 24.0f, TRACK_W * 0.5f + 0.1f, &yaw), k > 1 && k < 9 ? 0.2f : 1.3f);
}

// identical clones on marked spots for the shuffle
static void layout_shuffle(Round* r, Member* m, Peb* looks) {
    int n = r->n;
    float sp = 1.6f;
    V3 fwd = v3(sinf(r->cam_yaw), 0, cosf(r->cam_yaw));
    V3 right = v3(fwd.z, 0, -fwd.x);
    for (int i = 0; i < n; i++) {
        float x = (i - (n - 1) * 0.5f) * sp;
        float z = -x * x * 0.035f;
        V3 p = v3_add(r->c, v3_add(v3_scale(right, x), v3_scale(fwd, z)));
        p.y = ground_at(r, p.x, p.z);
        r->slot_pos[i] = p;
        r->slot_member[i] = i;
        member_init(&m[i], &looks[i], p, r->cam_yaw, B_SHUFFLE);
        m[i].slot = i;
        bound(p, 1.8f);
    }
    r->shuffle_n = n;
}

// ---------------------------------------------------------------- round build

static bool stays_put(const Member* mb) { return mb->beh == B_IDLE || mb->beh == B_SIT || mb->beh == B_MILL; }

// true when an upright thing at p (radius rad, standing between y0 and y1) blocks the view of q
static bool blocks(V3 eye, V3 q, V3 p, float rad, float y0, float y1) {
    float dx = q.x - eye.x, dz = q.z - eye.z, l2 = dx * dx + dz * dz;
    float t = ((p.x - eye.x) * dx + (p.z - eye.z) * dz) / maxf(l2, 1e-4f);
    if (t <= 0 || t >= 0.985f) return false;
    float ex = eye.x + dx * t - p.x, ez = eye.z + dz * t - p.z, y = eye.y + (q.y - eye.y) * t;
    return ex * ex + ez * ez < rad * rad && y > y0 && y < y1;
}

// what the hunt camera sees of a guest standing at p: 0 hidden, 1 head only or body only, 2 all of them
static int view_of(const Round* r, const Member* m, int self, V3 p, float h) {
    V3 eye = r->cam.eye;
    bool head = true, body = true;
    V3 qh = v3(p.x, p.y + h * 0.86f, p.z), qb = v3(p.x, p.y + h * 0.5f, p.z);
    for (int j = 0; j < r->n; j++) {
        const Member* o = &m[j];
        if (j == self || o->beh == B_RIDE || o->beh == B_RING || o->beh == B_RUN) continue;
        float top = o->pos.y + spot_member_height(o) * (o->beh == B_SIT ? 0.72f : 1.0f);
        head &= !blocks(eye, qh, o->pos, 0.17f, o->pos.y, top);
        body &= !blocks(eye, qb, o->pos, 0.17f, o->pos.y, top);
    }
    if (r->carousel) {
        // centre pole, platform with its riders, canopy
        for (int k = 0; k < 2; k++) {
            V3 q = k ? qb : qh;
            bool hid = blocks(eye, q, r->c, 0.42f, r->ground, r->ground + 2.9f) || blocks(eye, q, r->c, 1.4f, r->ground + 2.7f, r->ground + 3.5f) ||
                       blocks(eye, q, r->c, 2.7f, r->ground, r->ground + 1.1f);
            if (k) body &= !hid; else head &= !hid;
        }
    }
    return head + body;
}

// nobody stands exactly behind somebody else: whoever is covered takes a step to the side
static void open_views(Round* r, Member* m, Rng* rng) {
    V3 fwd = v3(sinf(r->cam_yaw), 0, cosf(r->cam_yaw)), right = v3(fwd.z, 0, -fwd.x);
    for (int pass = 0; pass < 3; pass++)
        for (int i = 0; i < r->n; i++) {
            Member* mb = &m[i];
            if (!stays_put(mb) || view_of(r, m, i, mb->pos, spot_member_height(mb)) == 2) continue;
            float side = rng_f(rng) < 0.5f ? 1 : -1;
            for (int k = 0; k < 8; k++) {
                V3 p = v3_add(mb->pos, v3_add(v3_scale(right, side * ((k & 1) ? -1 : 1) * (0.3f + 0.15f * (k / 2))), v3_scale(fwd, (k / 4) * 0.2f)));
                bool ok = !(r->carousel && v3_dist_xz(p, r->c) < 3.7f) && v3_dist_xz(p, r->spot_c) < r->R;
                for (int j = 0; j < r->n && ok; j++) ok = j == i || m[j].beh == B_RIDE || v3_dist_xz(p, m[j].pos) > 0.72f;
                for (int l = 0; l < s_nlanes && ok; l++) {
                    V3 q = v3_sub(p, r->c);
                    float x = v3_dot(q, right), z = v3_dot(q, fwd) / r->ring_k;
                    ok = fabsf(sqrtf(x * x + z * z) - s_lane[l]) > 0.6f;
                }
                if (!ok) continue;
                p.y = ground_at(r, p.x, p.z);
                if (view_of(r, m, i, p, spot_member_height(mb)) < 2) continue;
                mb->pos = mb->home = mb->goal = p;
                break;
            }
        }
}

static void swap_look(Member* a, Member* b) { Peb t = a->look; a->look = b->look; b->look = t; }

// keeps guest i where the camera can see it, and at least apart metres from other: returns the slot it
// ends up in. people who walk about are never hidden for long
static int trade_place(const Round* r, Member* m, Rng* rng, int i, int other, float apart) {
    for (int pass = 0; pass < 2; pass++) {
        int n = r->n, start = rng_int(rng, n);
        for (int k = -1; k < n; k++) {
            int j = k < 0 ? i : (start + k) % n;
            if (j == other || (k >= 0 && j == i)) continue;
            bool seen = !stays_put(&m[j]) || view_of(r, m, j, m[j].pos, spot_member_height(&m[j])) == 2;
            if (!seen || (pass == 0 && other >= 0 && v3_dist_xz(m[j].home, m[other].home) < apart)) continue;
            swap_look(&m[i], &m[j]);
            return j;
        }
    }
    return i;
}

// a swimmer's clothes are under the water, so anyone who only differs from the target there stays dry
static void dress_swimmers(Round* r, Member* m, Rng* rng) {
    for (int i = 0; i < r->n; i++) {
        if (m[i].beh != B_SWIM || (i != r->target && spot_look_diff(&m[i].look, &r->poster, DIFF_HEAD) >= 1.0f)) continue;
        int start = rng_int(rng, r->n);
        for (int k = 0; k < r->n; k++) {
            int j = (start + k) % r->n;
            if (m[j].beh == B_SWIM || j == r->target || spot_look_diff(&m[j].look, &r->poster, DIFF_HEAD) < 1.0f) continue;
            swap_look(&m[i], &m[j]);
            if (i == r->target) r->target = j;
            break;
        }
    }
}

static int crowd_size(RuleId rule, float d) {
    switch (rule) {
        case R_OFFBEAT: return 9 + (int)(d * 16);
        case R_MOOD: return 10 + (int)(d * 14);
        case R_SPEED: return 6 + (int)(d * 6);
        case R_COUNT: return 12 + (int)(d * 14);
        case R_SHUFFLE: return 5 + (int)(d * 4.5f);
        case R_SHADOW: return 14 + (int)(d * 22);
        case R_LIGHTS: return 16 + (int)(d * 26);
        case R_LOST: return 14 + (int)(d * 22);
        case R_SNAP: return 10 + (int)(d * 16);
        default: return 14 + (int)(d * 36);
    }
}

void spot_round_build(Round* r, Member* m, Rng* rng, const RoundSpec* spec) {
    static Peb looks[SPOT_MAX];
    RuleId rule = spec->rule;
    float d = spec->diff;
    int last_venue = r->venue;
    memset(r, 0, sizeof *r);
    r->rule = rule;
    r->diff = d;
    r->n = clampi(spec->n > 0 ? spec->n : crowd_size(rule, d), 4, SPOT_MAX);
    r->motion = spec->motion >= 0 ? spec->motion : clampf(0.12f + 0.8f * d + rng_range(rng, -0.1f, 0.1f), 0, 1);
    if (rule == R_SNAP) r->motion = 0;
    r->sim = lerpf(0.1f, 0.5f, d);
    r->target = r->twin = -1;
    r->venue = spec->venue >= 0 ? (VenueId)spec->venue : pick_venue(rule, r->n, last_venue, rng);
    r->tod = spec->tod >= 0 ? (TimeOfDay)spec->tod : pick_time(rule, rng);
    u64 tb0 = gettime();
    cast_reset(rng);
    int spot = VENUE_SPOT[r->venue];
    r->c = world_spot(spot);
    r->spot_c = r->c;
    r->R = minf(world_spot_radius(spot) > 0 ? world_spot_radius(spot) * 0.92f : VENUE_R[r->venue], VENUE_R[r->venue] + 1.0f);
    float facing = world_spot_yaw(spot);
    r->ground = r->c.y;
    r->sea_y = 0;
    // the landmark's natural facing points at the view worth having behind the crowd
    r->sea_dir = v3(sinf(facing), 0, cosf(facing));
    r->has_sea = r->venue == V_BEACH;
    if (r->venue == V_BAY) { r->c.y = 0; r->ground = 0; }
    r->swell = r->venue == V_BAY ? smoothstep(0.5f, 5.0f, -world_island_height(r->c.x, r->c.z)) : 0;
    s_nb = 0;
    s_ntaken = 0;
    s_nlanes = 0;
    s_round = r;
    r->ring_k = 0.62f;
    if (r->venue != V_PIER && r->venue != V_BAY) r->ground = ground_at(r, r->c.x, r->c.z);

    // camera direction first: formations face it. land venues look along the landmark's
    // facing (beach out to the surf, plaza toward the bay, pier out to sea, hilltop over the
    // cliffs); the bay looks back from the open water at the island
    static const float SPREAD[V_NUM] = {0.4f, 0.8f, 0.25f, 0.45f, 0.5f};
    float yaw = r->venue == V_BAY ? facing : facing + PI_F;
    yaw += rng_range(rng, -SPREAD[r->venue], SPREAD[r->venue]);
    r->cam_pitch = rule == R_MOOD ? 0.3f : rule == R_SHADOW ? 0.42f : rule == R_SPEED ? 0.62f
                 : rule == R_SHUFFLE || rule == R_OFFBEAT ? 0.5f : lerpf(0.64f, 0.58f, d);
    r->cam_yaw = clear_yaw(v3(r->c.x, r->ground + 0.6f, r->c.z), yaw, r->cam_pitch, 18);

    int n = r->n;
    switch (rule) {
        case R_WANTED:
        case R_LIGHTS:
        case R_SHADOW: {
            DiffMode mode = rule == R_SHADOW ? DIFF_SHAPE : DIFF_PORTRAIT;
            look_cast(&r->poster, rng);
            // a round head is no clue: the one to match always has an outline of its own
            for (int k = 0; rule == R_SHADOW && k < 24 && !spot_shape_distinct(&r->poster); k++) {
                if (rng_f(rng) < 0.5f) r->poster.hat = rng_f(rng) < 0.2f ? 7 : real_hat(rng);
                else r->poster.hair = rng_int(rng, PEB_HAIRS);
            }
            int near = (int)((n - 1) * r->sim);
            int muts = d > 0.55f ? 1 : 2;
            looks[0] = r->poster;
            for (int i = 1; i < n; i++) {
                if (i <= near) near_decoy(&looks[i], &r->poster, mode, muts, rng);
                else random_decoy(&looks[i], &r->poster, mode, rng);
            }
            r->target = 0;
            break;
        }
        case R_TWINS: {
            // everyone distinct except one exact pair; a few near-pairs make it tricky
            for (int i = 0; i < n; i++) {
                for (int tries = 0; tries < 40; tries++) {
                    if (i >= 2 && i < 2 + (int)(n * r->sim * 0.5f) && tries < 30) near_decoy(&looks[i], &looks[rng_int(rng, i)], DIFF_CROWD, 1, rng);
                    else look_crowd(&looks[i], rng, 0.45f);
                    bool ok = true;
                    for (int j = 0; j < i && ok; j++)
                        if (spot_look_diff(&looks[i], &looks[j], DIFF_CROWD) < 1.0f) ok = false;
                    if (ok) break;
                }
            }
            looks[1] = looks[0];
            r->target = 0;
            r->twin = 1;
            break;
        }
        case R_OFFBEAT:
        case R_MOOD:
            for (int i = 0; i < n; i++) {
                look_crowd(&looks[i], rng, 0.35f);
                if (rule == R_OFFBEAT) continue;
                // every face in the photo can be read: no glasses, beards or low brims
                looks[i].extra &= ~(PEB_EXTRA_GLASSES | PEB_EXTRA_BEARD | PEB_EXTRA_MUSTACHE);
                looks[i].glasses = looks[i].facial_hair = 0;
                if (looks[i].hat == 1 || looks[i].hat == 3) looks[i].hat = rng_f(rng) < 0.5f ? 4 : 0;
            }
            r->target = 0;
            break;
        case R_SNAP: {
            // everyone distinct; one guest will change one visible thing during the flash
            for (int i = 0; i < n; i++) {
                for (int tries = 0; tries < 30; tries++) {
                    look_crowd(&looks[i], rng, 0.45f);
                    bool ok = true;
                    for (int j = 0; j < i && ok; j++)
                        if (spot_look_diff(&looks[i], &looks[j], DIFF_CROWD) < 1.0f) ok = false;
                    if (ok) break;
                }
            }
            r->target = 0;
            r->snap_before = looks[0];
            for (int tries = 0; tries < 40; tries++) {
                r->snap_after = looks[0];
                mutate(&r->snap_after, DIFF_PORTRAIT, rng);
                if (r->snap_after.skin != looks[0].skin) continue;
                float dd = spot_look_diff(&r->snap_after, &looks[0], DIFF_CROWD);
                // subtler changes as it gets harder, always at least one clear difference
                if (dd >= 1.0f && dd <= lerpf(2.2f, 1.25f, d)) break;
            }
            r->snap_t = lerpf(4.6f, 2.8f, d);
            break;
        }
        case R_SPEED:
            for (int i = 0; i < n; i++) {
                look_crowd(&looks[i], rng, 0.4f);
                // distinct outfit colours so runners can be followed
                for (int tries = 0; tries < 30; tries++) {
                    bool ok = true;
                    for (int j = 0; j < i && ok; j++)
                        if (outfit_dist(looks[i].outfit, looks[j].outfit) < 30) ok = false;
                    if (ok) break;
                    looks[i].outfit = plain_outfit(rng);
                }
            }
            r->target = 0;
            break;
        case R_COUNT: {
            int k = 3 + (int)(d * 5.0f + rng_range(rng, 0, 2.0f));
            k = clampi(k, 2, n - 2);
            r->answer = k;
            r->count_kind = rng_f(rng) < 0.6f ? COUNT_HATS : COUNT_OUTFIT;
            u8 col = plain_outfit(rng);
            r->count_outfit = col;
            for (int i = 0; i < n; i++) {
                look_crowd(&looks[i], rng, 0.5f);
                if (r->count_kind == COUNT_HATS) {
                    looks[i].hat = i < k ? real_hat(rng) : 0;
                } else {
                    if (i < k) looks[i].outfit = col;
                    else looks[i].outfit = far_outfit(col, rng, 70);
                }
            }
            int lo = clampi(k - rng_int(rng, 4), 1, 99);
            for (int i = 0; i < 4; i++) r->opts[i] = lo + i;
            break;
        }
        case R_LOST: {
            // hatless candidates; the owner's hat lies in the lost & found crate
            int cand = clampi(2 + (int)(d * 4.5f), 2, 6);
            look_cast(&r->lost_look, rng);
            // a cap or a beanie: their colour follows the outfit, so the owner can be matched by it
            r->lost_look.hat = 1 + rng_int(rng, 2);
            looks[0] = r->lost_look;
            looks[0].hat = 0;
            for (int i = 1; i < n; i++) {
                look_crowd(&looks[i], rng, 1.0f);
                // everyone else has a hat of their own, and no mistake about it
                looks[i].hat = real_hat(rng);
                if (i < cand) {
                    looks[i].hat = 0;
                    looks[i].outfit = far_outfit(r->lost_look.outfit, rng, 70);
                } else if (rng_f(rng) < 0.3f + 0.4f * d) {
                    looks[i].hat = r->lost_look.hat;   // same hat style, other colours: red herrings
                    looks[i].outfit = far_outfit(r->lost_look.outfit, rng, 60);
                }
            }
            r->target = 0;
            break;
        }
        case R_SHUFFLE:
            look_cast(&r->poster, rng);
            for (int i = 0; i < n; i++) looks[i] = r->poster;
            r->target = rng_int(rng, n);
            break;
        default: break;
    }

    u64 tb1 = gettime();
    // formation
    switch (rule) {
        case R_OFFBEAT: layout_dance(r, m, looks); break;
        case R_MOOD: layout_photo(r, m, looks, rng); break;
        case R_SPEED: layout_track(r, m, looks, rng); break;
        case R_SHUFFLE: layout_shuffle(r, m, looks); break;
        default: layout_crowd(r, m, rng, looks); break;
    }
    if (rule == R_LOST) {
        // the table stands at the side of the crowd so it never blocks anyone
        V3 fwd = v3(sinf(r->cam_yaw), 0, cosf(r->cam_yaw)), side = v3(fwd.z, 0, -fwd.x);
        float area = 0;
        for (int i = 0; i < n; i++) area = maxf(area, v3_dist_xz(m[i].home, r->c));
        r->hat_pos = v3_add(r->c, v3_add(v3_scale(side, area + 1.5f), v3_scale(fwd, area * 0.3f)));
        r->hat_pos.y = ground_at(r, r->hat_pos.x, r->hat_pos.z);
        r->hat_yaw = r->cam_yaw - 0.35f;
        bound(r->hat_pos, 1.5f);
    }
    spot_fit_camera(r);
    open_views(r, m, rng);
    // the answer must not always sit in the first slot of a formation
    if (rule != R_SHUFFLE && rule != R_SPEED) {
        int a = r->target, b = r->twin;
        // keep formation positions, swap only identities between members
        for (int i = n - 1; i > 0; i--) {
            int j = rng_int(rng, i + 1);
            Peb t = m[i].look; m[i].look = m[j].look; m[j].look = t;
            if (a == i) a = j; else if (a == j) a = i;
            if (b == i) b = j; else if (b == j) b = i;
        }
        r->target = a;
        r->twin = b;
        // an answer standing behind something trades places with somebody in the open, and twins do
        // not stand side by side
        if (r->target >= 0) r->target = trade_place(r, m, rng, r->target, r->twin, 0);
        if (r->twin >= 0) r->twin = trade_place(r, m, rng, r->twin, r->target, 3.0f);
        if (rule == R_WANTED) dress_swimmers(r, m, rng);
    }

    u64 tb2 = gettime();
    // roles
    for (int i = 0; i < n; i++) {
        m[i].role = ROLE_DECOY;
        if (rule == R_COUNT) {
            bool counted = r->count_kind == COUNT_HATS ? m[i].look.hat != 0 : m[i].look.outfit == r->count_outfit;
            if (counted) m[i].role = ROLE_COUNTED;
        } else if (rule == R_LOST) {
            if (!m[i].look.hat) m[i].role = ROLE_CANDIDATE;
        } else if ((rule == R_WANTED || rule == R_LIGHTS || rule == R_SHADOW) && i != r->target) {
            DiffMode mode = rule == R_SHADOW ? DIFF_SHAPE : DIFF_PORTRAIT;
            if (spot_look_diff(&m[i].look, &r->poster, mode) < 2.6f) m[i].role = ROLE_NEAR;
        }
    }
    if (r->target >= 0) m[r->target].role = ROLE_TARGET;
    if (r->twin >= 0) m[r->twin].role = ROLE_TWIN;

    // rule-specific state
    if (rule == R_OFFBEAT) {
        r->lag = lerpf(0.5f, 0.28f, d);
    }
    if (rule == R_MOOD) {
        static const PebFace pairs[][2] = {{FACE_HAPPY, FACE_SAD}, {FACE_GRIN, FACE_SURPRISED}, {FACE_HAPPY, FACE_SLEEPY},
                                           {FACE_SURPRISED, FACE_HAPPY}, {FACE_GRIN, FACE_DETERMINED}, {FACE_HAPPY, FACE_WINK}};
        int p = clampi((int)(d * 4.0f) + rng_int(rng, 3), 0, ARRAY_LEN(pairs) - 1);
        r->face_crowd = pairs[p][0];
        r->face_odd = pairs[p][1];
        for (int i = 0; i < n; i++) m[i].base_face = i == r->target ? r->face_odd : r->face_crowd;
    }
    if (rule == R_SHUFFLE) {
        r->shuffle_left = 4 + (int)(d * 8.0f);
        r->shuffle_step = lerpf(0.8f, 0.42f, d);
        r->shuffle_mark = 1.7f;
    }
    if (rule == R_LIGHTS) r->lanterns = true;
    // texts: confident, quiz-show plain
    const char* nm = r->poster.name;
    switch (rule) {
        case R_WANTED: snprintf(r->ask, sizeof r->ask, "Find %s", nm); snprintf(r->sub, sizeof r->sub, "Somewhere in this crowd."); break;
        case R_TWINS: snprintf(r->ask, sizeof r->ask, "Find the identical pair"); snprintf(r->sub, sizeof r->sub, "Two guests match exactly. Pick both."); break;
        case R_OFFBEAT: snprintf(r->ask, sizeof r->ask, "Who is off the beat?"); snprintf(r->sub, sizeof r->sub, "Everyone moves together, except one."); break;
        case R_MOOD: snprintf(r->ask, sizeof r->ask, "One expression is different"); snprintf(r->sub, sizeof r->sub, "Look closely at every face."); break;
        case R_LIGHTS: snprintf(r->ask, sizeof r->ask, "Find %s in the dark", nm); snprintf(r->sub, sizeof r->sub, "Your pointer is a flashlight."); break;
        case R_SHADOW: snprintf(r->ask, sizeof r->ask, "Which silhouette is %s?", nm); snprintf(r->sub, sizeof r->sub, "Match the hair and hat shape."); break;
        case R_SPEED: snprintf(r->ask, sizeof r->ask, "Who is the fastest?"); snprintf(r->sub, sizeof r->sub, "Watch the joggers, then pick."); break;
        case R_COUNT:
            if (r->count_kind == COUNT_HATS) { snprintf(r->ask, sizeof r->ask, "How many hats?"); snprintf(r->sub, sizeof r->sub, "Count everyone wearing one."); }
            else { snprintf(r->ask, sizeof r->ask, "How many in this color?"); snprintf(r->sub, sizeof r->sub, "Count the matching outfits."); }
            break;
        case R_LOST: snprintf(r->ask, sizeof r->ask, "Whose hat is this?"); snprintf(r->sub, sizeof r->sub, "Match it to its owner's colors."); break;
        case R_SHUFFLE: snprintf(r->ask, sizeof r->ask, "Where is %s now?", nm); snprintf(r->sub, sizeof r->sub, "Keep your eyes on %s.", nm); break;
        case R_SNAP: snprintf(r->ask, sizeof r->ask, "Who changed?"); snprintf(r->sub, sizeof r->sub, "Memorize the crowd. After the flash, one guest is different."); break;
        default: break;
    }
    u64 tb3 = gettime();
    if (test_active())
        test_log("spot build looks=%.2fms layout=%.2fms rest=%.2fms fit=%.2fms", ticks_to_microsecs(tb1 - tb0) / 1000.0f,
                 ticks_to_microsecs(tb2 - tb1) / 1000.0f, ticks_to_microsecs(tb3 - tb2) / 1000.0f, ticks_to_microsecs(gettime() - tb3) / 1000.0f);
}

// the camera flash moment: the chosen guest swaps one visible detail
void spot_snap_apply(void) {
    Round* r = &spot_g.r;
    if (r->rule != R_SNAP || r->snap_done || r->target < 0) return;
    spot_g.m[r->target].look = r->snap_after;
    r->snap_done = true;
}

// ---------------------------------------------------------------- camera fit

static Mtx s_pview;
static float s_pf;
static float s_round_right = 820;
static Camera s_pcam;
static bool s_pvalid;

bool spot_project(const Camera* cam, V3 w, float* x, float* y, float* depth) {
    if (!s_pvalid || memcmp(&s_pcam, cam, sizeof *cam)) {
        s_pcam = *cam;
        V3 eye = cam->eye, up = v3(0, 1, 0), tgt = cam->target;
        guLookAt(s_pview, &eye, &up, &tgt);
        s_pf = 1.0f / tanf(cam->fovy * PI_F / 360.0f);
        s_pvalid = true;
    }
    guVector v;
    guVecMultiply(s_pview, &w, &v);
    float zn = cam->znear > 0 ? cam->znear : 0.1f;
    if (v.z > -zn) return false;
    float f = s_pf;
    float aspect = UI_W / UI_H;
    float nx = (f / aspect) * v.x / -v.z, ny = f * v.y / -v.z;
    *x = (nx * 0.5f + 0.5f) * UI_W;
    *y = (0.5f - ny * 0.5f) * UI_H;
    if (depth) *depth = -v.z;
    return true;
}

static void make_cam(Camera* c, V3 target, float yaw, float pitch, float dist) {
    c->eye = cam_eye(target, yaw, pitch, dist);
    c->target = target;
    c->up = v3(0, 1, 0);
    c->fovy = SPOT_FOV;
    c->znear = 0.3f;
    c->zfar = 400;
}

static bool fits(const Camera* c, float top, float bottom, float* bx0, float* by0, float* bx1, float* by1) {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (int i = 0; i < s_nb; i++) {
        float x, y;
        if (!spot_project(c, s_bounds[i], &x, &y, NULL)) return false;
        x0 = minf(x0, x); x1 = maxf(x1, x);
        y0 = minf(y0, y); y1 = maxf(y1, y);
    }
    if (bx0) { *bx0 = x0; *by0 = y0; *bx1 = x1; *by1 = y1; }
    return x0 >= 34 && x1 <= s_round_right && y0 >= top && y1 <= bottom;
}

void spot_fit_camera(Round* r) {
    float top = 84, bottom = UI_H - 92;
    r->safe_bottom = bottom;
    r->safe_right = r->rule == R_COUNT ? UI_W - 150 : UI_W - 34;
    if (s_nb == 0) bound_disc(r->c, 4, 12);
    s_round_right = r->safe_right;
    V3 ctr = v3(0, 0, 0);
    for (int i = 0; i < s_nb; i++) ctr = v3_add(ctr, s_bounds[i]);
    ctr = v3_scale(ctr, 1.0f / s_nb);
    V3 target = ctr;
    float dist = 20;
    for (int pass = 0; pass < 2; pass++) {
        float lo = 3, hi = 80;
        for (int it = 0; it < 15; it++) {
            float mid = (lo + hi) * 0.5f;
            Camera c;
            make_cam(&c, target, r->cam_yaw, r->cam_pitch, mid);
            if (fits(&c, top, bottom, NULL, NULL, NULL, NULL)) hi = mid; else lo = mid;
        }
        dist = hi;
        Camera c;
        make_cam(&c, target, r->cam_yaw, r->cam_pitch, dist);
        float x0, y0, x1, y1;
        fits(&c, top, bottom, &x0, &y0, &x1, &y1);
        // shift the look-at point so the crowd sits centred in the safe area
        float ex = (x0 + x1) * 0.5f - (34 + s_round_right) * 0.5f, ey = (y0 + y1) * 0.5f - (top + bottom) * 0.5f;
        V3 fwd = v3_norm(v3_sub(c.target, c.eye));
        V3 right = v3_norm(v3_cross(fwd, v3(0, 1, 0)));
        V3 upv = v3_cross(right, fwd);
        float px_per_unit = UI_H / (2.0f * dist * tanf(SPOT_FOV * PI_F / 360.0f));
        target = v3_add(target, v3_add(v3_scale(right, ex / px_per_unit), v3_scale(upv, -ey / px_per_unit)));
    }
    // pebs have width, and small formations should not fill the screen edge to edge
    float min_d = r->rule == R_MOOD ? 4.4f : r->rule == R_OFFBEAT ? 9.5f : 9.0f;
    dist = maxf(dist * 1.03f + 0.4f, min_d);
    r->cam_dist = dist;
    r->cam_target = target;
    make_cam(&r->cam, target, r->cam_yaw, r->cam_pitch, dist);
}

// ---------------------------------------------------------------- motion

float spot_member_height(const Member* mb) { return peb_height(&mb->look) * (mb->look.hat ? 1.12f : 1.0f); }

V3 spot_member_center(const Member* mb) {
    float h = spot_member_height(mb);
    V3 p = mb->pos;
    if (mb->beh == B_SWIM || mb->beh == B_TUBE) return v3(p.x, spot_g.r.sea_y + h * 0.25f, p.z);
    if (mb->beh == B_RIDE) return v3(p.x, p.y + h * 0.25f, p.z);
    return v3(p.x, p.y + h * 0.55f, p.z);
}

void spot_react(int idx, React rc, float dur, float face_yaw) { spot_react_after(idx, rc, dur, face_yaw, 0); }

// delayed reactions ripple out from the found guest instead of the whole crowd snapping at once
void spot_react_after(int idx, React rc, float dur, float face_yaw, float delay) {
    if (idx < 0 || idx >= spot_g.r.n) return;
    Member* mb = &spot_g.m[idx];
    mb->react = rc;
    mb->react_t = dur;
    mb->react_yaw = face_yaw;
    mb->react_delay = delay;
    mb->pose.squash = rc == REACT_WIN ? 0.35f : rc == REACT_SHRUG ? -0.3f : 0.15f;
}

bool spot_is_answer(int idx) {
    const Round* r = &spot_g.r;
    if (idx < 0) return false;
    if (r->rule == R_TWINS) return idx == r->target || idx == r->twin;
    if (r->rule == R_COUNT) return false;
    return idx == r->target;
}

static void set_anim(Member* mb, PebAnim a) {
    if (mb->pose.anim != a) { mb->pose.anim = a; mb->pose.t = 0; }
}

// where horse k hangs on its pole when the carousel has turned by ang, and which way it runs
void spot_horse(const Round* r, int k, float ang, V3* pos, float* yaw) {
    float a = ang + TAU_F * k / HORSES;
    *pos = v3(r->c.x + cosf(a) * CAROUSEL_R, r->ground + CAROUSEL_TOP + 0.1f * sinf(ang * 4 + k * 2.4f), r->c.z + sinf(a) * CAROUSEL_R);
    *yaw = atan2f(-sinf(a), cosf(a));
}

// dance routine: 8 beats of bounce, spin, wave, hop. lag shifts the off-beat dancer
static void dance(Member* mb, float beats) {
    float b = beats < 0 ? 0 : beats;
    int move = ((int)floorf(b) / 2) % 4;
    float f = b - floorf(b);
    float in2 = fmodf(b, 2.0f) / 2.0f;
    float base = spot_g.r.cam_yaw;
    float hop = 0;
    switch (move) {
        case 0: set_anim(mb, PEB_IDLE); hop = 0.10f * sinf(f * PI_F); mb->yaw = base; break;
        case 1: set_anim(mb, PEB_IDLE); hop = 0.06f * sinf(f * PI_F); mb->yaw = base + TAU_F * ease_in_out(in2); break;
        case 2: set_anim(mb, PEB_WAVE); hop = 0.05f * sinf(f * PI_F); mb->yaw = base + 0.45f * sinf(in2 * TAU_F); break;
        default: set_anim(mb, PEB_JUMP); hop = 0.32f * sinf(f * PI_F); mb->yaw = base; break;
    }
    mb->pose.t = f * 0.5f;
    mb->pose.squash = f < 0.15f ? -0.22f * (1 - f / 0.15f) : 0.12f * sinf(f * PI_F);
    mb->pos = v3(mb->home.x, mb->home.y + hop, mb->home.z);
    mb->pose.face = FACE_HAPPY;
}

// joggers keep to their own lane until somebody is in the way, then swing round them. the one behind
// does most of the giving way
static void spread_runners(Member* m, int n, float dt) {
    static float push[SPOT_MAX];
    const float len = track_len(0), edge = TRACK_W * 0.5f - 0.28f;
    for (int i = 0; i < n; i++) {
        float f = (m[i].lane - m[i].rad) * 0.9f;
        for (int j = 0; j < n; j++) {
            if (j == i) continue;
            float ds = m[j].ang - m[i].ang;
            ds = (ds - floorf(ds + 0.5f)) * len;   // metres ahead of i
            float closing = (m[i].react == REACT_WIN ? 0 : m[i].spd) - (m[j].react == REACT_WIN ? 0 : m[j].spd);
            float reach = 1.1f + 0.45f * maxf(0, ds > 0 ? closing : -closing);
            float dl = m[i].rad - m[j].rad, gap = 0.6f - fabsf(dl);
            if (fabsf(ds) > reach || gap <= 0) continue;
            float side = fabsf(dl) > 0.02f ? signf(dl) : (m[i].lane >= m[j].lane ? 1.0f : -1.0f) * (i < j ? 1.0f : -1.0f);
            f += side * gap * (1 - smoothstep(reach * 0.55f, reach, fabsf(ds))) * (ds > 0 ? 11.0f : 4.0f);
        }
        push[i] = clampf(f, -1.9f, 1.9f);
    }
    for (int i = 0; i < n; i++) m[i].rad = clampf(m[i].rad + push[i] * dt, -edge, edge);
}

static void separation(Member* m, int n) {
    for (int i = 0; i < n; i++) {
        if (m[i].beh != B_MILL) continue;
        for (int j = 0; j < n; j++) {
            if (i == j || m[j].beh == B_RIDE || m[j].beh == B_RUN) continue;
            float dx = m[i].pos.x - m[j].pos.x, dz = m[i].pos.z - m[j].pos.z;
            float d2 = dx * dx + dz * dz;
            if (d2 < 0.85f * 0.85f && d2 > 1e-6f) {
                float d = sqrtf(d2), push = (0.85f - d) * 0.5f;
                m[i].pos.x += dx / d * push;
                m[i].pos.z += dz / d * push;
            }
        }
    }
}

void spot_crowd_update(float dt) {
    Round* r = &spot_g.r;
    Member* m = spot_g.m;
    Rng* rng = &spot_g.rng;
    bool frozen_world = spot_g.phase == PH_CARD && spot_g.first_round;
    float t = spot_g.t;
    if (r->carousel) r->carousel_ang += r->carousel_w * dt;
    bool racing = spot_g.phase == PH_HUNT || spot_g.phase == PH_REVEAL || spot_g.phase == PH_TIMEUP;
    if (r->rule == R_SPEED && racing) spread_runners(m, r->n, dt);
    if (r->dance_floor && racing) r->beats += dt * maxf(music_bpm(), 60) * spot_g.tempo / 60.0f;

    for (int i = 0; i < r->n; i++) {
        Member* mb = &m[i];
        PebAnim anim = PEB_IDLE;
        float spd = 0;
        // hands placed over the animation: a pole to hold, a wave from a seat
        V3 hand[2] = {{0, 0, 0}, {0, 0, 0}};
        float hand_w[2] = {0, 0};
        float wave = sinf(t * 9 + mb->phase) * 0.05f;
        bool reacting = mb->react_t > 0 && mb->react_delay <= 0;
        mb->pose.face = mb->base_face;
        switch (mb->beh) {
            case B_IDLE:
            case B_SIT: {
                anim = mb->beh == B_SIT ? PEB_SIT : PEB_IDLE;
                mb->fidget -= dt;
                if (mb->fidget <= 0 && !frozen_world) {
                    float u = rng_f(rng);
                    // grown-up crowd life: mostly glancing around and turning, the odd wave
                    if (mb->beh == B_SIT) { mb->turn_to = r->cam_yaw + rng_range(rng, -0.8f, 0.8f); mb->fidget = rng_range(rng, 2, 6); }
                    else if (u < 0.16f && r->rule != R_SNAP) { mb->wait = 1.3f; mb->base_anim = PEB_WAVE; mb->fidget = rng_range(rng, 4, 9); }
                    else if (u < 0.55f) { mb->pose.look_x = rng_range(rng, -0.8f, 0.8f); mb->pose.look_y = rng_range(rng, -0.2f, 0.3f); mb->fidget = rng_range(rng, 1.0f, 3.5f); }
                    else { mb->turn_to = r->cam_yaw + rng_range(rng, -1.0f, 1.0f) * (r->rule == R_MOOD ? 0.35f : 1.0f); mb->pose.look_x = 0; mb->fidget = rng_range(rng, 1.5f, 5); }
                }
                if (mb->wait > 0 && mb->beh == B_IDLE) {
                    mb->wait -= dt;
                    anim = mb->base_anim;
                }
                mb->yaw = approach_angle(mb->yaw, mb->turn_to, 3.0f);
                mb->pos = mb->home;
                if (r->rule == R_MOOD) mb->pos.y = mb->home.y + 0.025f * sinf(t * 3 + mb->phase);
                break;
            }
            case B_MILL: {
                if (mb->wait > 0) {
                    mb->wait -= frozen_world ? 0 : dt;
                    anim = PEB_IDLE;
                    mb->yaw = approach_angle(mb->yaw, mb->turn_to, 3.0f);
                    if (mb->wait <= 0) {
                        // next stroll target inside the home area, away from others
                        for (int k = 0; k < 8; k++) {
                            float a = rng_range(rng, 0, TAU_F), rr = rng_range(rng, 0.5f, mb->rad);
                            V3 g = v3(mb->home.x + cosf(a) * rr, mb->home.y, mb->home.z + sinf(a) * rr);
                            {
                                V3 fw = v3(sinf(r->cam_yaw), 0, cosf(r->cam_yaw)), rt = v3(fw.z, 0, -fw.x);
                                V3 q = v3_sub(g, r->c);
                                float ex = v3_dot(q, rt) / (r->area_x + 0.3f), ez = v3_dot(q, fw) / (r->area_z + 0.3f);
                                if (r->area_x > 0 && ex * ex + ez * ez > 1.0f) continue;
                                if (v3_dist_xz(g, r->spot_c) > r->R - 0.5f) continue;
                            }
                            if (r->carousel && v3_dist_xz(g, r->c) < 3.6f) continue;
                            mb->goal = g;
                            break;
                        }
                    }
                } else {
                    V3 dv = v3_sub(mb->goal, mb->pos);
                    dv.y = 0;
                    float dl = v3_len(dv);
                    if (dl < 0.15f) {
                        mb->wait = rng_range(rng, 0.6f, 2.8f - 1.4f * r->motion);
                        mb->turn_to = r->cam_yaw + rng_range(rng, -1.2f, 1.2f);
                    } else {
                        float s = mb->spd;
                        V3 step = v3_scale(dv, minf(s * dt, dl) / dl);
                        mb->pos = v3_add(mb->pos, step);
                        mb->yaw = approach_angle(mb->yaw, atan2f(dv.x, dv.z), 8.0f);
                        anim = PEB_WALK;
                        spd = s;
                    }
                }
                mb->pos.y = ground_at(r, mb->pos.x, mb->pos.z);
                break;
            }
            case B_RING: {
                if (!frozen_world) mb->ang += mb->angv * dt;
                V3 fw = v3(sinf(r->cam_yaw), 0, cosf(r->cam_yaw)), rt = v3(fw.z, 0, -fw.x);
                float cx = cosf(mb->ang) * mb->rad, cz = sinf(mb->ang) * mb->rad * r->ring_k;
                float gx = mb->home.x + rt.x * cx + fw.x * cz, gz = mb->home.z + rt.z * cx + fw.z * cz;
                mb->pos = v3(gx, ground_at(r, gx, gz), gz);
                float tx = -sinf(mb->ang) * mb->angv, tz = cosf(mb->ang) * mb->angv * r->ring_k;
                V3 tan = v3_add(v3_scale(rt, tx), v3_scale(fw, tz));
                mb->yaw = atan2f(tan.x, tan.z);
                anim = PEB_WALK;
                spd = mb->spd;
                break;
            }
            case B_SWIM: {
                if (!frozen_world) mb->ang += mb->angv * dt;
                // stopping to react, a swimmer treads water: upright, in up to the chest
                mb->tread = approach(mb->tread, reacting && (mb->react == REACT_WIN || mb->react == REACT_SHRUG) ? 1.0f : 0.0f, 7);
                float sink = lerpf(0.2f, spot_member_height(mb) * 0.6f, mb->tread);
                mb->pos = v3(mb->home.x + cosf(mb->ang) * mb->rad, r->sea_y - sink + 0.04f * sinf(t * 2.4f + mb->phase), mb->home.z + sinf(mb->ang) * mb->rad);
                mb->pos.y += spot_swell(mb->pos.x, mb->pos.z);
                V3 tan = v3(-sinf(mb->ang) * mb->angv, 0, cosf(mb->ang) * mb->angv);
                mb->yaw = approach_angle(mb->yaw, atan2f(tan.x, tan.z), 4.0f);
                anim = PEB_SWIM;
                spd = fabsf(mb->angv) * mb->rad + 0.4f;
                break;
            }
            case B_TUBE: {
                if (!frozen_world) mb->ang += mb->angv * dt * 0.25f;
                mb->pos = v3(mb->home.x + cosf(mb->ang) * mb->rad, r->sea_y - 0.04f + 0.03f * sinf(t * 1.9f + mb->phase), mb->home.z + sinf(mb->ang) * mb->rad);
                mb->pos.y += spot_swell(mb->pos.x, mb->pos.z);
                mb->yaw = approach_angle(mb->yaw, r->cam_yaw + 0.6f * sinf(t * 0.3f + mb->phase), 1.0f);
                mb->fidget -= dt;
                if (mb->fidget <= 0) { mb->wait = 1.4f; mb->fidget = rng_range(rng, 3, 8); }
                // wave from the seat: standing up would put them through the ring
                anim = PEB_SIT;
                if (mb->wait > 0) {
                    mb->wait -= dt;
                    hand[0] = v3(-0.25f + wave, 0.42f, 0.08f);
                    hand_w[0] = 1;
                    mb->pose.face = FACE_HAPPY;
                }
                break;
            }
            case B_RIDE: {
                // side-saddle, facing out, a hand on the pole
                float run;
                V3 h;
                spot_horse(r, mb->slot, r->carousel_ang, &h, &run);
                mb->pos = v3(h.x - sinf(run) * 0.21f, h.y + 0.8f, h.z - cosf(run) * 0.21f);
                mb->yaw = atan2f(h.x - r->c.x, h.z - r->c.z);
                mb->pose.seat_h = 0.36f;
                hand[0] = v3(-0.21f, 0.2f, 0.02f);
                hand_w[0] = 1;
                anim = PEB_SIT;
                break;
            }
            case B_RUN: {
                if (racing && mb->react != REACT_WIN) mb->ang += mb->spd / track_len(0) * dt;
                float yaw;
                mb->pos = spot_track_point(r, mb->ang, mb->rad, &yaw);
                mb->pos.y = ground_at(r, mb->pos.x, mb->pos.z);
                mb->yaw = yaw;
                anim = racing ? PEB_RUN : PEB_IDLE;
                spd = racing ? mb->spd : 0;
                if (racing) mb->pose.face = FACE_DETERMINED;
                break;
            }
            case B_SHUFFLE: {
                anim = PEB_IDLE;
                if (mb->spd <= 0.05f) mb->yaw = approach_angle(mb->yaw, r->cam_yaw, 9.0f);
                // spot_g drives positions for the shuffle; walking cadence follows the move
                if (mb->spd > 0.05f) { anim = PEB_RUN; spd = mb->spd; }
                break;
            }
            case B_DANCE: {
                // everyone waits for the music's next beat; someone picked out stops dancing to react
                if (!racing || reacting) { mb->pos = mb->home; mb->yaw = approach_angle(mb->yaw, r->cam_yaw, 9); break; }
                dance(mb, r->beats - (i == r->target ? r->lag : 0));
                anim = mb->pose.anim;
                break;
            }
        }

        // reactions override the behaviour
        if (mb->react_t > 0 && mb->react_delay > 0) mb->react_delay -= dt;
        else if (mb->react_t > 0) {
            mb->react_t -= dt;
            // people on a horse or in a ring react from their seat, swimmers from the water
            bool seated = mb->beh == B_RIDE || mb->beh == B_TUBE, busy = seated || mb->beh == B_RUN || mb->beh == B_SWIM;
            switch (mb->react) {
                case REACT_WIN:
                    anim = seated ? PEB_SIT : mb->beh == B_SWIM ? PEB_WAVE : PEB_CELEBRATE;
                    mb->pose.face = FACE_GRIN;
                    if (seated) {
                        hand[1] = v3(0.24f - wave, 0.44f, 0.06f);
                        hand_w[1] = 1;
                        if (mb->beh == B_TUBE) { hand[0] = v3(-0.24f + wave, 0.44f, 0.06f); hand_w[0] = 1; }
                    }
                    if (mb->beh != B_RIDE) mb->yaw = approach_angle(mb->yaw, r->cam_yaw, 6);
                    break;
                case REACT_SHRUG:
                    if (mb->beh != B_RUN) anim = seated ? PEB_SIT : PEB_IDLE;
                    mb->pose.face = FACE_SURPRISED;
                    if (mb->beh != B_RIDE && mb->beh != B_RUN) mb->yaw = approach_angle(mb->yaw, r->cam_yaw, 6);
                    break;
                case REACT_SAD: if (!busy) anim = PEB_SAD; mb->pose.face = FACE_SAD; break;
                case REACT_GASP: if (!busy) anim = PEB_IDLE; mb->pose.face = FACE_SURPRISED; break;
                case REACT_CLAP: if (!busy) anim = PEB_CHEER; mb->pose.face = FACE_HAPPY; break;
                default: break;
            }
            if ((mb->react == REACT_GASP || mb->react == REACT_CLAP) && !busy) mb->yaw = approach_angle(mb->yaw, mb->react_yaw, 5);
            if (busy && mb->beh != B_SWIM && mb->beh != B_RUN) spd = 0;
            if (!busy || mb->react == REACT_WIN) spd = 0;
            if (mb->react_t <= 0) mb->react = REACT_NONE;
        }

        for (int k = 0; k < 2; k++) {
            if (hand_w[k] > 0) mb->pose.hand_at[k] = mb->pose.hand_w[k] < 0.05f ? hand[k] : v3_lerp(mb->pose.hand_at[k], hand[k], 0.35f);
            mb->pose.hand_w[k] = approach(mb->pose.hand_w[k], hand_w[k], 11);
        }
        if (mb->beh != B_DANCE || reacting || !racing) {
            set_anim(mb, anim);
            mb->pose.speed = spd;
            mb->pose.t += dt * (frozen_world ? 0.0f : 1.0f);
            mb->pose.squash = approach(mb->pose.squash, 0, 9);
        }
    }
    separation(m, r->n);

    // shuffle choreography: swap pairs of clones along arcs
    if (r->rule == R_SHUFFLE) {
        static V3 was[SPOT_MAX];
        for (int i = 0; i < r->n; i++) {
            m[i].spd = 0;
            was[i] = m[i].pos;
        }
        if (spot_g.phase == PH_WATCH && spot_g.pt > r->shuffle_mark) {
            float st = spot_g.pt - r->shuffle_mark;
            if (r->sw_n == 0 && r->shuffle_left > 0 && st >= r->shuffle_t) {
                // start the next swap: one pair, or two at once when it gets hard
                r->sw_n = (r->diff > 0.45f && r->n >= 6 && rng_f(rng) < 0.5f) ? 2 : 1;
                int used = 0;
                for (int k = 0; k < r->sw_n; k++) {
                    int a, b, guard = 0;
                    do {
                        a = rng_int(rng, r->n);
                        b = rng_int(rng, r->n);
                        // the marked clone gets moved often so watching it matters
                        if (k == 0 && rng_f(rng) < 0.55f) a = m[r->target].slot;
                        guard++;
                    } while ((a == b || (used & (1 << a)) || (used & (1 << b)) || abs(a - b) > 3) && guard < 60);
                    if (guard >= 60) { r->sw_n = k; break; }
                    used |= (1 << a) | (1 << b);
                    r->sw_a[k] = a;
                    r->sw_b[k] = b;
                }
                r->shuffle_t = st;
                r->shuffle_left--;
                sfx_play(SFX_DASH, 0.35f, 1.1f + rng_range(rng, -0.1f, 0.1f), 0);
            }
            if (r->sw_n > 0) {
                float f = (st - r->shuffle_t) / r->shuffle_step;
                float e = ease_in_out(f);
                for (int k = 0; k < r->sw_n; k++) {
                    int sa = r->sw_a[k], sb = r->sw_b[k];
                    int ma = r->slot_member[sa], mbi = r->slot_member[sb];
                    V3 pa = r->slot_pos[sa], pb = r->slot_pos[sb];
                    V3 fwd = v3(sinf(r->cam_yaw), 0, cosf(r->cam_yaw));
                    float arc = sinf(e * PI_F) * (0.9f + 0.15f * fabsf((float)(sa - sb)));
                    m[ma].pos = v3_add(v3_lerp(pa, pb, e), v3_scale(fwd, arc));
                    m[mbi].pos = v3_add(v3_lerp(pb, pa, e), v3_scale(fwd, -arc));
                    // feet and body follow the path actually covered this step
                    for (int q = 0; q < 2; q++) {
                        Member* w = &m[q ? mbi : ma];
                        V3 go = v3_sub(w->pos, was[q ? mbi : ma]);
                        float v = sqrtf(go.x * go.x + go.z * go.z) / dt;
                        w->spd = f < 1 ? maxf(v, 0.1f) : 0;
                        if (v > 0.4f) w->yaw = approach_angle(w->yaw, atan2f(go.x, go.z), 16);
                    }
                }
                if (f >= 1) {
                    for (int k = 0; k < r->sw_n; k++) {
                        int sa = r->sw_a[k], sb = r->sw_b[k];
                        int ma = r->slot_member[sa], mbi = r->slot_member[sb];
                        r->slot_member[sa] = mbi;
                        r->slot_member[sb] = ma;
                        m[mbi].slot = sa;
                        m[ma].slot = sb;
                        m[ma].pos = r->slot_pos[sb];
                        m[mbi].pos = r->slot_pos[sa];
                    }
                    r->sw_n = 0;
                    r->shuffle_t = st + 0.06f;
                }
            }
        }
        for (int i = 0; i < r->n; i++) {
            if (m[i].spd > 0.05f) set_anim(&m[i], PEB_RUN);
            m[i].pose.speed = m[i].spd;
            m[i].pos.y = ground_at(r, m[i].pos.x, m[i].pos.z);
        }
        // the marked clone shows off before the shuffle
        if (spot_g.phase == PH_WATCH && spot_g.pt < r->shuffle_mark) {
            Member* tg = &m[r->target];
            set_anim(tg, spot_g.pt > 0.3f ? PEB_CHEER : PEB_IDLE);
            tg->pose.face = FACE_GRIN;
        }
    }
}

// ---------------------------------------------------------------- projection + picking

// how far the sea stands above or below its level here
float spot_swell(float x, float z) { return spot_g.r.swell > 0 ? spot_g.r.swell * ws_wave(x, z) : 0; }

void spot_crowd_project(const Camera* cam) {
    Round* r = &spot_g.r;
    for (int i = 0; i < r->n; i++) {
        Member* mb = &spot_g.m[i];
        float h = spot_member_height(mb);
        V3 feet = mb->pos;
        if (mb->beh == B_SWIM || mb->beh == B_TUBE) feet.y = r->sea_y - 0.05f;
        V3 head = v3(mb->pos.x, mb->pos.y + h, mb->pos.z);
        if (mb->beh == B_SIT || mb->beh == B_TUBE) head.y -= h * 0.22f;
        if (mb->beh == B_RIDE) { head.y -= h * 0.32f; feet.y -= 0.32f; }
        if (mb->beh == B_SWIM) head.y = r->sea_y + h * 0.42f;
        float fx, fy, hx, hy, dz;
        bool a = spot_project(cam, feet, &fx, &fy, &dz);
        bool b = spot_project(cam, head, &hx, &hy, NULL);
        bool was = mb->vis;
        float osx = mb->sx, osy = mb->sy;
        mb->vis = a && b && hx > -120 && hx < UI_W + 120 && fy > -60 && hy < UI_H + 60;
        if (!mb->vis) { mb->vsx = mb->vsy = 0; continue; }
        mb->sx = (fx + hx) * 0.5f;
        mb->fy = fy;
        mb->hy = hy;
        mb->sy = (fy + hy) * 0.5f;
        mb->depth = dz;
        mb->px_h = fabsf(fy - hy);
        float ppu = mb->px_h / maxf(h, 0.3f);
        float wscale = 0.85f + 0.3f * mb->look.width / 255.0f;
        mb->r = maxf(0.36f * wscale * ppu, 11.0f);
        if (was) {
            mb->vsx = lerpf(mb->vsx, mb->sx - osx, 0.3f);
            mb->vsy = lerpf(mb->vsy, mb->sy - osy, 0.3f);
        }
    }
}

static float seg_dist(float px, float py, float ax, float ay, float bx, float by) {
    float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
    float t = l2 > 1e-4f ? clampf(((px - ax) * dx + (py - ay) * dy) / l2, 0, 1) : 0;
    float cx = ax + dx * t - px, cy = ay + dy * t - py;
    return sqrtf(cx * cx + cy * cy);
}

// front-most peb whose body capsule holds the point; otherwise the nearest within a
// generous margin. ties resolve by index, so the same input always picks the same peb
int spot_pick(float x, float y) {
    Round* r = &spot_g.r;
    int best = -1;
    float bz = 1e9f;
    for (int i = 0; i < r->n; i++) {
        Member* mb = &spot_g.m[i];
        if (!mb->vis || !mb->pickable) continue;
        float top = mb->hy + mb->r * 0.8f, bot = mb->fy - mb->r * 0.8f;
        if (bot < top) bot = top = mb->sy;
        float d = seg_dist(x, y, mb->sx, top, mb->sx, bot);
        if (d <= mb->r && mb->depth < bz) { bz = mb->depth; best = i; }
    }
    if (best >= 0) return best;
    float bd = 1e9f;
    for (int i = 0; i < r->n; i++) {
        Member* mb = &spot_g.m[i];
        if (!mb->vis || !mb->pickable) continue;
        float top = mb->hy + mb->r * 0.8f, bot = mb->fy - mb->r * 0.8f;
        if (bot < top) bot = top = mb->sy;
        float d = seg_dist(x, y, mb->sx, top, mb->sx, bot) - mb->r;
        if (d <= 12.0f && d < bd) { bd = d; best = i; }
    }
    return best;
}
