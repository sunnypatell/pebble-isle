// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the water's inhabitants: two dozen species with their own haunts, depths and habits. fish
// cruise their patch, notice a bait, inspect it, nibble, and either take it or lose interest
#include "reel.h"
#include "../../core/audio.h"
#include "../../core/fx.h"
#include "../../core/test.h"
#include "../../core/world.h"

#define RGB(x) 0x##x

// fields in Species order: lengths in cm, grams = k * cm^3, colours back/side/belly/accent
const Species SPECIES[N_SPECIES] = {
    {"Glass Sprat", HAB_OPEN, SH_SPRAT, RAR_COMMON, FT_SPLASHER, PAT_PLAIN, 6, 8, 15, 0.008f, 0.6f, 0.35f, 1.5f, 0.7f, 0.6f, 0.15f, 0,
     RGB(6a8ca0), RGB(c8dce4), RGB(f2f6f6), RGB(9ab8c8)},
    {"Pier Snapper", HAB_PILINGS, SH_PERCH, RAR_COMMON, FT_RUNNER, PAT_SCALES, 3, 22, 48, 0.014f, 1.0f, 0.75f, 0.9f, 0.35f, 0.45f, 0.6f, 0,
     RGB(b0404a), RGB(e0707a), RGB(f6d6d0), RGB(f0b040)},
    {"Sandbar Bream", HAB_SANDBAR, SH_DEEP, RAR_COMMON, FT_SPLASHER, PAT_STRIPES, 3, 18, 40, 0.018f, 1.2f, 0.6f, 0.8f, 0.5f, 0.3f, 0.5f, 0,
     RGB(7c8a8a), RGB(d4d6cc), RGB(f6f4ea), RGB(d8b250)},
    {"Barred Mackerel", HAB_OPEN, SH_TORPEDO, RAR_COMMON, FT_RUNNER, PAT_BARS, 4, 24, 44, 0.009f, 1.1f, 0.45f, 1.6f, 0.3f, 0.95f, 0.7f, 0,
     RGB(2c6e74), RGB(9cc8c4), RGB(f0f2ee), RGB(1c3c44)},
    {"Kelp Wrasse", HAB_WEED, SH_PERCH, RAR_COMMON, FT_DIVER, PAT_MOTTLE, 1, 16, 34, 0.013f, 1.1f, 0.9f, 0.7f, 0.4f, 0.4f, 0.45f, 0,
     RGB(4c7a3c), RGB(9cb860), RGB(e8dca8), RGB(e07a34)},
    {"Banded Perch", HAB_PILINGS, SH_DEEP, RAR_COMMON, FT_DIVER, PAT_BARS, 2, 14, 30, 0.019f, 1.0f, 1.0f, 0.6f, 0.3f, 0.25f, 0.45f, 0,
     RGB(6c5a30), RGB(c8a864), RGB(f0e4c0), RGB(3a2e1c)},
    {"Speckled Flounder", HAB_SANDBAR, SH_FLAT, RAR_UNCOMMON, FT_SLUGGER, PAT_SPOTS, 1, 22, 55, 0.012f, 1.6f, 9.0f, 0.35f, 0.6f, 0.1f, 0.6f, 0,
     RGB(b8a07a), RGB(cab48c), RGB(f4efe4), RGB(6c5a40)},
    {"Channel Bass", HAB_CHANNEL, SH_PERCH, RAR_UNCOMMON, FT_RUNNER, PAT_SCALES, 1, 38, 90, 0.012f, 1.2f, 1.4f, 1.0f, 0.3f, 0.6f, 1.0f, 0,
     RGB(8a5a30), RGB(d09a5c), RGB(f2e2c8), RGB(201810)},
    {"Moon Pompano", HAB_SANDBAR, SH_DEEP, RAR_UNCOMMON, FT_RUNNER, PAT_PLAIN, 3, 25, 50, 0.020f, 1.5f, 0.5f, 1.3f, 0.55f, 0.55f, 0.85f, 0,
     RGB(7c98a4), RGB(dce6e8), RGB(fafaf4), RGB(f2c840)},
    {"Harbor Grouper", HAB_PILINGS, SH_GROUPER, RAR_UNCOMMON, FT_DIVER, PAT_MOTTLE, 1, 40, 100, 0.017f, 1.2f, 1.4f, 0.5f, 0.25f, 0.35f, 1.2f, 0,
     RGB(5a4836), RGB(8c7454), RGB(cab89a), RGB(32261c)},
    {"Needle Barracuda", HAB_OPEN, SH_NEEDLE, RAR_UNCOMMON, FT_RUNNER, PAT_BARS, 1, 55, 120, 0.006f, 1.3f, 0.4f, 1.8f, 0.35f, 1.0f, 1.0f, 0,
     RGB(4c6470), RGB(c4d2d8), RGB(f2f4f2), RGB(2c3c48)},
    {"Dawn Parrotfish", HAB_WEED, SH_PARROT, RAR_UNCOMMON, FT_SPLASHER, PAT_SCALES, 2, 28, 60, 0.016f, 1.4f, 0.8f, 0.7f, 0.5f, 0.2f, 0.7f, 0,
     RGB(2a9a8a), RGB(58c4b0), RGB(f0c8b4), RGB(f08a6a)},
    {"Sapphire Damsel", HAB_WEED, SH_DEEP, RAR_COMMON, FT_SPLASHER, PAT_PLAIN, 4, 8, 14, 0.022f, 0.8f, 0.7f, 0.8f, 0.6f, 0.4f, 0.15f, 0,
     RGB(1c4ab8), RGB(3a78e0), RGB(9cc4f4), RGB(f6d040)},
    {"Gilded Tilefish", HAB_CHANNEL, SH_TORPEDO, RAR_RARE, FT_DIVER, PAT_SPOTS, 1, 40, 80, 0.011f, 2.0f, 2.0f, 0.6f, 0.4f, 0.3f, 0.9f, 0,
     RGB(4a5a74), RGB(8c9cb4), RGB(eae6dc), RGB(f2c44a)},
    {"Ghost Bonefish", HAB_SANDBAR, SH_TORPEDO, RAR_RARE, FT_RUNNER, PAT_STRIPES, 2, 40, 75, 0.011f, 1.8f, 0.4f, 1.7f, 0.8f, 0.5f, 1.1f, 14,
     RGB(8ca0a4), RGB(dfe8ea), RGB(fafcfa), RGB(5c7078)},
    {"Ribbon Moray", HAB_PILINGS, SH_EEL, RAR_RARE, FT_DIVER, PAT_MOTTLE, 1, 60, 140, 0.0016f, 1.6f, 1.3f, 0.5f, 0.3f, 0.2f, 0.9f, 0,
     RGB(5a6a28), RGB(a8b444), RGB(d8d888), RGB(2e3414)},
    {"Pebble Puffer", HAB_WEED, SH_PUFFER, RAR_COMMON, FT_SPLASHER, PAT_SPOTS, 1, 12, 28, 0.030f, 0.5f, 0.7f, 0.4f, 0.2f, 0.3f, 0.2f, 0,
     RGB(7a6a48), RGB(c8b88a), RGB(f6f0dc), RGB(3a2e20)},
    {"Island Trevally", HAB_CHANNEL, SH_DEEP, RAR_UNCOMMON, FT_RUNNER, PAT_PLAIN, 3, 40, 90, 0.017f, 1.2f, 0.6f, 1.6f, 0.3f, 0.85f, 1.3f, 0,
     RGB(36506c), RGB(a8bccc), RGB(f0f2f0), RGB(f0d050)},
    {"Sand Ray", HAB_SANDBAR, SH_RAY, RAR_UNCOMMON, FT_SLUGGER, PAT_SPOTS, 1, 40, 110, 0.009f, 1.1f, 9.0f, 0.45f, 0.5f, 0.05f, 1.2f, 0,
     RGB(a08a64), RGB(b49c74), RGB(f2eee4), RGB(3c7ab0)},
    {"Sunfin Dorado", HAB_CHANNEL, SH_TORPEDO, RAR_RARE, FT_JUMPER, PAT_SPOTS, 1, 60, 130, 0.008f, 1.8f, 0.4f, 1.7f, 0.3f, 0.95f, 1.3f, 20,
     RGB(2a8a5a), RGB(a8c850), RGB(f4e070), RGB(2a6ad0)},
    {"Crown Snook", HAB_PILINGS, SH_NEEDLE, RAR_RARE, FT_JUMPER, PAT_STRIPES, 1, 50, 100, 0.0095f, 1.7f, 0.7f, 1.0f, 0.6f, 0.7f, 1.1f, 0,
     RGB(6a6a4c), RGB(d4ccaa), RGB(f6f2e4), RGB(1a1a14)},
    {"Gilded Snapper", HAB_OPEN, SH_PERCH, RAR_LEGEND, FT_RUNNER, PAT_SCALES, 1, 35, 60, 0.015f, 5.0f, 0.6f, 1.0f, 0.6f, 0.5f, 0.9f, 18,
     RGB(c08a1c), RGB(f2c444), RGB(fff0b4), RGB(fff6d0)},
    {"Rust Rockcod", HAB_PILINGS, SH_GROUPER, RAR_COMMON, FT_DIVER, PAT_SPOTS, 1, 20, 40, 0.018f, 1.0f, 1.2f, 0.5f, 0.25f, 0.3f, 0.6f, 0,
     RGB(9a3c24), RGB(d06a40), RGB(f2c8a8), RGB(5a1c10)},
    {"The Old One", HAB_PILINGS, SH_GROUPER, RAR_LEGEND, FT_SLUGGER, PAT_MOTTLE, 1, 130, 170, 0.016f, 1.5f, 1.5f, 0.4f, 0.9f, 0.15f, 2.0f, 0,
     RGB(3c3a32), RGB(66604e), RGB(a8a08a), RGB(d0c8b0)},
    {"Old Boot", HAB_OPEN, SH_BOOT, RAR_JUNK, FT_DEADWEIGHT, PAT_PLAIN, 1, 28, 32, 0.022f, 0, 9.0f, 0, 0, 0, 0.4f, 0,
     RGB(4a3626), RGB(5c4430), RGB(6c5038), RGB(2a1e14)},
    {"Tin Can", HAB_PILINGS, SH_CAN, RAR_JUNK, FT_DEADWEIGHT, PAT_PLAIN, 1, 11, 13, 0.06f, 0, 9.0f, 0, 0, 0, 0.25f, 0,
     RGB(8a8e90), RGB(b8bcbe), RGB(c8a440), RGB(a84030)},
    {"Old Bottle", HAB_OPEN, SH_BOTTLE, RAR_JUNK, FT_DEADWEIGHT, PAT_PLAIN, 1, 24, 28, 0.03f, 0, 9.0f, 0, 0, 0, 0.3f, 0,
     RGB(3a6a48), RGB(5a9a6c), RGB(8ac49a), RGB(e8dcc0)},
    {"Kelp Clump", HAB_WEED, SH_KELP, RAR_JUNK, FT_DEADWEIGHT, PAT_PLAIN, 1, 30, 50, 0.01f, 0, 9.0f, 0, 0, 0, 0.35f, 0,
     RGB(3c5a24), RGB(5a7a30), RGB(7c9a44), RGB(2a4018)},
};

Fish g_fish[MAX_FISH];
static float s_respawn_t;
static int s_school_next;
static float s_hint_t;
static Rng s_frng;
static float s_wanted_t;                 // seconds the water has gone without the fish a request asks for
static float s_lonely[MAX_ANGLERS];      // seconds a bait has sat with no fish showing interest
static float s_lonely_at[MAX_ANGLERS];   // when the nearest fish comes for a look anyway

// ---------------------------------------------------------------- the water's shape


static float ell(float x, float z, float cx, float cz, float rx, float rz) {
    float dx = (x - cx) / rx, dz = (z - cz) / rz;
    return dx * dx + dz * dz;
}

int habitat_at(float x, float z) {
    if (z < 51.0f && x > 67.0f && x < 85.5f) return HAB_PILINGS;
    if (ell(x, z, 89.0f, 53.0f, 2.2f, 4.6f) < 1.0f) return HAB_PILINGS;   // the old jetty
    if (ell(x, z, 66.5f, 55.5f, 4.6f, 3.4f) < 1.0f) return HAB_WEED;
    if (ell(x, z, 63.0f, 70.0f, 5.5f, 9.5f) < 1.0f) return HAB_SANDBAR;
    if (x > 84.5f && z > 56.0f) return HAB_CHANNEL;
    return HAB_OPEN;
}

V3 habitat_center(int hab) {
    switch (hab) {
        case HAB_PILINGS: return v3(76.0f, 0, 48.6f);
        case HAB_WEED: return v3(66.5f, 0, 55.5f);
        case HAB_SANDBAR: return v3(63.5f, 0, 69.0f);
        case HAB_CHANNEL: return v3(91.0f, 0, 66.0f);
        default: return v3(76.5f, 0, 61.0f);
    }
}

static float habitat_radius(int hab) {
    switch (hab) {
        case HAB_PILINGS: return 6.5f;
        case HAB_WEED: return 3.8f;
        case HAB_SANDBAR: return 6.5f;
        case HAB_CHANNEL: return 8.0f;
        default: return 7.5f;
    }
}

bool in_water(float x, float z) {
    if (x < WATER_X0 || x > WATER_X1 || z < WATER_Z0 || z > WATER_Z1) return false;
    return water_depth(x, z) > 0.35f;
}

float fish_weight(int sp, float len) { return SPECIES[sp].k * len * len * len; }

int fish_points(int sp, float grams) {
    const Species* s = &SPECIES[sp];
    if (s->mult <= 0) return 0;
    float kg = grams * 0.001f;
    int p = (int)(100.0f * powf(kg, 0.75f) * s->mult + 0.5f);
    return p < 1 ? 1 : p;
}

// ---------------------------------------------------------------- spawning

static float fish_y(const Fish* f) {
    const Species* s = &SPECIES[f->sp];
    float d = water_depth(f->p.x, f->p.z);
    if (s->depth > 5.0f) return -maxf(0.25f, d - 0.10f);     // bottom dwellers lie on the sand
    return -clampf(s->depth, 0.25f, maxf(0.25f, d - 0.3f));
}

static V3 random_in(int hab, float r) {
    V3 c = habitat_center(hab);
    for (int k = 0; k < 24; k++) {
        float a = rng_range(&s_frng, 0, TAU_F), d = sqrtf(rng_f(&s_frng)) * r;
        V3 p = v3(c.x + cosf(a) * d, 0, c.z + sinf(a) * d * (hab == HAB_SANDBAR ? 1.4f : 1.0f));
        if (in_water(p.x, p.z) && (hab == HAB_OPEN || habitat_at(p.x, p.z) == hab)) return p;
    }
    return c;
}

static int free_slot(void) {
    for (int i = 0; i < MAX_FISH; i++)
        if (!g_fish[i].live) return i;
    return -1;
}

int fish_count(void) {
    int n = 0;
    for (int i = 0; i < MAX_FISH; i++) n += g_fish[i].live;
    return n;
}

static int spawn_one(int sp, V3 at, int school) {
    int i = free_slot();
    if (i < 0) return -1;
    const Species* s = &SPECIES[sp];
    Fish* f = &g_fish[i];
    memset(f, 0, sizeof *f);
    f->live = true;
    f->sp = (u8)sp;
    // lengths lean small: most fish are average, a few are whoppers
    float u = rng_f(&s_frng), v = rng_f(&s_frng);
    float t = sp_junk(sp) ? u : (u * 0.6f + u * v * 0.4f) * (g_frenzy ? 1.08f : 1.0f);
    f->len = lerpf(s->len_min, s->len_max, saturate(t));
    f->grams = fish_weight(sp, f->len);
    f->p = at;
    f->home = at;
    f->home_r = habitat_radius(s->hab) * (s->hab == HAB_OPEN ? 1.0f : 0.8f);
    f->yaw = rng_range(&s_frng, -PI_F, PI_F);
    f->speed = s->speed * 0.5f;
    f->state = F_CRUISE;
    f->lure = -1;
    f->goal = at;
    f->timer = rng_range(&s_frng, 0.2f, 2.0f);
    f->life = s->brief > 0 ? s->brief * rng_range(&s_frng, 0.8f, 1.2f) : 0;
    f->sway = rng_range(&s_frng, 0, TAU_F);
    f->school_id = school;
    f->p.y = fish_y(f);
    return i;
}

static void spawn_species(int sp, bool edge) {
    const Species* s = &SPECIES[sp];
    V3 at = random_in(s->hab, habitat_radius(s->hab));
    if (edge) {
        // newcomers swim in from open water at the far edge or out of the channel
        float side = rng_f(&s_frng);
        if (s->hab == HAB_CHANNEL || side < 0.5f) at = v3(rng_range(&s_frng, 86, 100), 0, rng_range(&s_frng, 74, 83));
        else at = v3(rng_range(&s_frng, 62, 92), 0, rng_range(&s_frng, 78, 83));
        if (!in_water(at.x, at.z)) at = random_in(s->hab, habitat_radius(s->hab));
    }
    int n = s->school > 1 ? s->school / 2 + rng_int(&s_frng, 2) : 1;
    int sid = ++s_school_next;
    V3 home = random_in(s->hab, habitat_radius(s->hab));
    for (int k = 0; k < n; k++) {
        V3 p = v3(at.x + rng_range(&s_frng, -0.7f, 0.7f), 0, at.z + rng_range(&s_frng, -0.7f, 0.7f));
        if (!in_water(p.x, p.z)) p = at;
        int i = spawn_one(sp, p, n > 1 ? sid : 0);
        if (i < 0) break;
        if (edge) g_fish[i].goal = g_fish[i].home = home;
    }
}

// weighted pick: commons fill the water, rarer things now and then, junk sometimes
static int pick_species(void) {
    float w[N_SPECIES], total = 0;
    for (int i = 0; i < N_SPECIES; i++) {
        const Species* s = &SPECIES[i];
        float k = s->rarity == RAR_COMMON ? 1.0f : s->rarity == RAR_UNCOMMON ? 0.42f : s->rarity == RAR_RARE ? 0.12f : s->rarity == RAR_JUNK ? 0.3f : 0.035f;
        if (i == SP_OLDONE) k = 0;                // only on its own terms
        // a request for a species keeps a few of them about
        if (g_ladder && REQUESTS[g_stage].sp == i && i != SP_OLDONE) k = maxf(k, 0.5f) * 4.0f;
        if (g_frenzy && (s->chase > 0.6f)) k *= 2.2f;
        if (g_frenzy && s->rarity == RAR_JUNK) k *= 0.3f;
        if (i == SP_SPRAT) k *= 0.6f;
        w[i] = k;
        total += k;
    }
    float r = rng_f(&s_frng) * total;
    for (int i = 0; i < N_SPECIES; i++) {
        r -= w[i];
        if (r <= 0) return i;
    }
    return SP_SNAPPER;
}

void fish_init(u32 seed) {
    memset(g_fish, 0, sizeof g_fish);
    s_frng.s = seed * 1664525u + 1013904223u;
    s_respawn_t = 0;
    s_school_next = 0;
    s_hint_t = 0;
    s_wanted_t = 0;
    memset(s_lonely, 0, sizeof s_lonely);
    for (int a = 0; a < MAX_ANGLERS; a++) s_lonely_at[a] = rng_range(&s_frng, 2.5f, 6.0f);
}

static bool lure_in_water(const Angler* A);
static void begin_take(Fish* f);

// a bait in fishy water never sits forever: after a while the nearest fish comes to look
static void lonely_baits(void) {
    for (int a = 0; a < g_nang; a++) {
        Angler* A = &g_ang[a];
        // a bait left on the bottom sometimes hooks junk: a can by the posts, kelp in the weed, a boot
        if (lure_in_water(A) && A->fish < 0 && !g_frenzy) {
            int hab = habitat_at(A->lure.x, A->lure.z);
            float rate = hab == HAB_PILINGS || hab == HAB_WEED ? 0.014f : 0.008f;
            bool biting = false;
            for (int i = 0; i < MAX_FISH && !biting; i++)
                biting = g_fish[i].live && g_fish[i].lure == a && (g_fish[i].state == F_NIBBLE || g_fish[i].state == F_TAKE);
            if (!biting && rng_f(&s_frng) < rate * DT) {
                int sp = hab == HAB_PILINGS ? SP_CAN : hab == HAB_WEED ? SP_KELP : rng_f(&s_frng) < 0.6f ? SP_BOOT : SP_BOTTLE;
                int j = spawn_one(sp, v3(A->lure.x, 0, A->lure.z), 0);
                if (j >= 0) {
                    for (int i = 0; i < MAX_FISH; i++)
                        if (i != j && g_fish[i].live && g_fish[i].lure == a && (g_fish[i].state == F_NOTICE || g_fish[i].state == F_INSPECT)) {
                            g_fish[i].state = F_CRUISE;
                            g_fish[i].lure = -1;
                        }
                    g_fish[j].lure = a;
                    begin_take(&g_fish[j]);
                    s_lonely[a] = 0;
                    continue;
                }
            }
        }
        bool courted = false;
        for (int i = 0; i < MAX_FISH && !courted; i++) courted = g_fish[i].live && g_fish[i].lure == a;
        if (!lure_in_water(A) || courted || A->fish >= 0) {
            s_lonely[a] = 0;
            continue;
        }
        s_lonely[a] += DT * (g_frenzy ? 2.0f : 1.0f);
        if (s_lonely[a] < s_lonely_at[a]) continue;
        s_lonely[a] = 0;
        s_lonely_at[a] = rng_range(&s_frng, 2.5f, 6.0f);
        // a bait dragged over the bottom junk snags it: the float goes down like a bite
        int snag = -1;
        for (int i = 0; i < MAX_FISH && snag < 0; i++)
            if (g_fish[i].live && sp_junk(g_fish[i].sp) && g_fish[i].state == F_CRUISE && v3_dist_xz(g_fish[i].p, A->lure) < 3.5f) snag = i;
        if (snag >= 0 && rng_f(&s_frng) < 0.6f) {
            g_fish[snag].lure = a;
            begin_take(&g_fish[snag]);
            continue;
        }
        int best = -1;
        float bd = 13.0f;
        for (int i = 0; i < MAX_FISH; i++) {
            Fish* f = &g_fish[i];
            if (!f->live || f->state != F_CRUISE || sp_junk(f->sp) || f->spook > 0.3f) continue;
            // the locals come first: a fish of the bait's own patch counts as nearer
            float d = v3_dist_xz(f->p, A->lure) * (habitat_at(A->lure.x, A->lure.z) == SPECIES[f->sp].hab ? 0.55f : 1.0f) * (f->sp == SP_SPRAT ? 2.2f : 1.0f);
            if (d < bd) {
                bd = d;
                best = i;
            }
        }
        if (best >= 0) {
            g_fish[best].state = F_NOTICE;
            g_fish[best].lure = a;
            g_fish[best].timer = 9.0f;
        }
    }
}

static int count_of(int sp) {
    int n = 0;
    for (int i = 0; i < MAX_FISH; i++) n += g_fish[i].live && g_fish[i].sp == sp;
    return n;
}

// every habitat is stocked so each spot is worth a cast; a later request only tops up what has run out
void fish_spawn_round(bool fresh) {
    static const int stock[] = {
        SP_SNAPPER, SP_SNAPPER, SP_PERCH, SP_ROCKCOD,           // pilings
        SP_WRASSE, SP_DAMSEL, SP_PUFFER, SP_PARROT,             // weed
        SP_BREAM, SP_POMPANO, SP_FLOUNDER, SP_RAY,              // sandbar
        SP_BASS, SP_TREVALLY,                                   // channel
        SP_MACKEREL, SP_SPRAT, SP_BARRACUDA, SP_BARRACUDA,      // open water
    };
    if (!fresh) {
        for (int i = 0; i < MAX_FISH; i++) {
            Fish* f = &g_fish[i];
            if (!f->live) continue;
            if (f->state == F_LANDED) f->live = false;
            else if (f->state == F_HOOKED) fish_release(i, true);
            f->lure = -1;
        }
        for (int k = 0; k < ARRAY_LEN(stock); k++)
            if (!count_of(stock[k])) spawn_species(stock[k], false);
        int sp = REQUESTS[g_stage].sp;
        for (int k = 0; k < 2 && sp >= 0 && sp != SP_OLDONE; k++) spawn_species(sp, false);
        return;
    }
    memset(g_fish, 0, sizeof g_fish);
    for (int k = 0; k < ARRAY_LEN(stock); k++) spawn_species(stock[k], false);
    // one wildcard that differs per seed
    int extra[] = {SP_GROUPER, SP_SNOOK, SP_EEL, SP_TILEFISH};
    spawn_species(extra[rng_int(&s_frng, ARRAY_LEN(extra))], false);
    spawn_species(SP_BOOT + rng_int(&s_frng, 4), false);
    if (rng_f(&s_frng) < 0.6f) spawn_species(SP_BOOT + rng_int(&s_frng, 4), false);
    if (g_ladder && REQUESTS[g_stage].sp >= 0 && REQUESTS[g_stage].sp != SP_OLDONE) {
        spawn_species(REQUESTS[g_stage].sp, false);
        spawn_species(REQUESTS[g_stage].sp, false);
    }
}

// a bait worked back along the bottom catches on whatever junk lies in its path
static void drag_snags(void) {
    for (int a = 0; a < g_nang; a++) {
        Angler* A = &g_ang[a];
        if (A->st != A_WAIT || A->move_t <= 0 || A->fish >= 0) continue;
        for (int i = 0; i < MAX_FISH; i++) {
            Fish* f = &g_fish[i];
            if (!f->live || !sp_junk(f->sp) || f->state != F_CRUISE || v3_dist_xz(f->p, A->lure) > 1.2f) continue;
            bool courted = false;
            for (int k = 0; k < MAX_FISH && !courted; k++) courted = g_fish[k].live && g_fish[k].lure == a;
            if (!courted && rng_f(&s_frng) < 0.05f) {
                f->lure = a;
                begin_take(f);
            }
            break;
        }
    }
}

// the frenzy: bait balls push in from the open water with the hunters behind them
void fish_frenzy(void) {
    spawn_species(SP_SPRAT, false);
    spawn_species(SP_SPRAT, false);
    spawn_species(SP_MACKEREL, true);
    spawn_species(SP_TREVALLY, true);
}

// the old one shows itself only to anglers who keep a quiet bait by the pilings
static void maybe_old_one(void) {
    for (int i = 0; i < MAX_FISH; i++)
        if (g_fish[i].live && g_fish[i].sp == SP_OLDONE) return;
    bool ladder_call = g_ladder && REQUESTS[g_stage].sp == SP_OLDONE;
    for (int a = 0; a < g_nang; a++) {
        Angler* A = &g_ang[a];
        if (A->st != A_WAIT || habitat_at(A->lure.x, A->lure.z) != HAB_PILINGS || A->still_t < 3.0f) continue;
        // about one match in eight for a quiet angler by the posts; on call in its request
        float rate = ladder_call ? 0.2f : 0.0012f;
        if (rng_f(&s_frng) < rate * DT) {
            V3 p = v3(clampf(A->lure.x + rng_range(&s_frng, -2.5f, 2.5f), 70, 82), 0, 47.6f);
            int f = spawn_one(SP_OLDONE, p, 0);
            if (f >= 0) {
                g_fish[f].home = p;
                g_fish[f].home_r = 2.5f;
                test_log("reel: the old one surfaces near angler %d", a);
            }
            return;
        }
    }
}

// ---------------------------------------------------------------- behaviour helpers

static float lure_appeal(const Fish* f, const Angler* A) {
    const Species* s = &SPECIES[f->sp];
    if (sp_junk(f->sp)) return 0;
    float moving = A->move_t > 0 ? 1.0f : 0.0f;
    float still = smoothstep(0.8f, 2.6f, A->still_t);
    float twitch = A->twitch_t < 1.4f ? 1.0f : 0.0f;
    float a = 0.25f + s->chase * (1.0f * moving + 0.7f * twitch) + (1.0f - s->chase) * 0.75f * still;
    // fidgety baits put the wary off
    if (A->recent_twitch > 3) a *= 1.0f - s->wary * 0.7f;
    // a bait in the fish's own patch is natural food
    if (habitat_at(A->lure.x, A->lure.z) == s->hab) a *= 1.8f;
    else if (s->hab != HAB_OPEN && v3_dist_xz(A->lure, f->home) > f->home_r + 4.0f) a *= 0.6f;
    if (g_frenzy) a *= 1.8f;
    // a bait ball is there to be hunted, not caught
    if (f->sp == SP_SPRAT) a *= 0.35f;
    return a;
}

static bool lure_in_water(const Angler* A) { return A->active && A->st == A_WAIT; }

static void steer_to(Fish* f, V3 goal, float speed, float turn) {
    float dx = goal.x - f->p.x, dz = goal.z - f->p.z;
    float want = atan2f(dx, dz);
    f->yaw = approach_angle(f->yaw, want, turn);
    f->speed = approach(f->speed, speed, 3.0f);
}

static void move_fish(Fish* f) {
    float nx = f->p.x + sinf(f->yaw) * f->speed * DT, nz = f->p.z + cosf(f->yaw) * f->speed * DT;
    if (in_water(nx, nz) || f->state == F_HOOKED || f->state == F_LEAVE) {
        f->p.x = nx;
        f->p.z = nz;
    } else {
        // bounce off the shallows and the area's edge
        f->yaw = wrap_pi(f->yaw + PI_F * 0.6f);
        f->goal = f->home;
    }
    float ty = fish_y(f);
    f->p.y = approach(f->p.y, ty, 2.0f);
    f->sway += DT * (2.0f + f->speed * 6.0f);
    f->sway_amp = approach(f->sway_amp, 0.25f + f->speed * 0.35f, 4.0f);
}

void fish_spook_near(V3 p, float r, float amount) {
    for (int i = 0; i < MAX_FISH; i++) {
        Fish* f = &g_fish[i];
        if (!f->live || f->state == F_HOOKED || f->state == F_LANDED || sp_junk(f->sp)) continue;
        float d = v3_dist_xz(f->p, p);
        if (d > r) continue;
        float k = amount * (1 - d / r) * (0.4f + SPECIES[f->sp].wary);
        f->spook += k;
        if (f->spook > 0.8f && f->state != F_FLEE) {
            if (f->lure >= 0 && (f->state == F_NIBBLE || f->state == F_TAKE)) g_ang[f->lure].dip_v -= 0.6f;
            f->state = F_FLEE;
            f->timer = rng_range(&s_frng, 1.2f, 2.4f);
            f->lure = -1;
            float away = atan2f(f->p.x - p.x, f->p.z - p.z);
            f->yaw = away;
            f->speed = SPECIES[f->sp].speed * 2.4f;
        }
    }
}

void fish_lure_event(int angler, V3 p, int kind) {
    if (kind == 0) {
        // the plop: curious fish come, the wariest scatter right under it
        fish_spook_near(p, 1.4f, 0.6f);
    } else if (kind == 1) {
        fish_spook_near(p, 1.0f, 0.25f);
    } else {
        fish_spook_near(p, 3.0f, 1.2f);
    }
    (void)angler;
}

void fish_hook(int fi, int angler) {
    Fish* f = &g_fish[fi];
    const Species* s = &SPECIES[f->sp];
    f->state = F_HOOKED;
    // where the angler cast is where it counts as caught
    f->hook_hab = (u8)habitat_at(g_ang[angler].c1.x, g_ang[angler].c1.z);
    f->lure = angler;
    f->stamina = 1.0f;
    f->phase = s->fight == FT_DEADWEIGHT ? FP_REST : FP_RUN;
    f->phase_t = s->fight == FT_DEADWEIGHT ? 99 : rng_range(&s_frng, 0.6f, 1.3f);
    f->run_dir = atan2f(f->p.x - g_ang[angler].at.x, f->p.z - g_ang[angler].at.z) + rng_range(&s_frng, -0.9f, 0.9f);
    f->last_done = false;
    f->jumped = false;
    f->jump_t = 0;
    // the rest of a school bolts
    if (f->school_id)
        for (int i = 0; i < MAX_FISH; i++)
            if (i != fi && g_fish[i].live && g_fish[i].school_id == f->school_id && g_fish[i].state != F_HOOKED &&
                g_fish[i].state != F_LANDED) {
                g_fish[i].state = F_FLEE;
                g_fish[i].timer = 1.5f;
                g_fish[i].lure = -1;
                g_fish[i].speed = SPECIES[g_fish[i].sp].speed * 2.0f;
            }
}

void fish_release(int fi, bool spooked) {
    Fish* f = &g_fish[fi];
    if (!f->live) return;
    f->p.z = maxf(f->p.z, WATER_Z0 + 0.05f);   // lost under the rail: back to where it can swim
    f->lure = -1;
    f->state = spooked ? F_FLEE : F_CRUISE;
    f->timer = rng_range(&s_frng, 1.5f, 3.0f);
    // even a calm let-go leaves it shy of that bait for a few seconds
    f->spook = spooked ? 1.0f : 0.75f;
    f->speed = SPECIES[f->sp].speed * (spooked ? 2.2f : 1.0f);
    f->yaw = rng_range(&s_frng, -PI_F, PI_F);
    f->interest = 0;
}

// ---------------------------------------------------------------- per fish

static void think_cruise(Fish* f, int idx) {
    const Species* s = &SPECIES[f->sp];
    f->timer -= DT;
    if (f->timer <= 0 || v3_dist_xz(f->p, f->goal) < 0.4f) {
        f->timer = rng_range(&s_frng, 1.5f, 4.5f);
        // schools follow their first member's plan
        int lead = -1;
        if (f->school_id)
            for (int k = 0; k < MAX_FISH; k++)
                if (g_fish[k].live && g_fish[k].school_id == f->school_id && g_fish[k].state != F_LANDED && g_fish[k].state != F_HOOKED) {
                    lead = k;
                    break;
                }
        if (lead >= 0 && lead != idx) f->goal = v3_add(g_fish[lead].goal, v3(rng_range(&s_frng, -0.8f, 0.8f), 0, rng_range(&s_frng, -0.8f, 0.8f)));
        else {
            float a = rng_range(&s_frng, 0, TAU_F), d = sqrtf(rng_f(&s_frng)) * f->home_r;
            V3 g = v3(f->home.x + cosf(a) * d, 0, f->home.z + sinf(a) * d);
            // the scent of a bait carries: now and then a fish drifts over to see what it is
            if (!sp_junk(f->sp) && rng_f(&s_frng) < 0.4f)
                for (int k = 0; k < g_nang; k++) {
                    int a2 = (idx + k) % g_nang;
                    if (lure_in_water(&g_ang[a2]) && v3_dist_xz(g_ang[a2].lure, f->p) < 10.0f) {
                        g = v3(g_ang[a2].lure.x + rng_range(&s_frng, -1.5f, 1.5f), 0, g_ang[a2].lure.z + rng_range(&s_frng, -1.5f, 1.5f));
                        break;
                    }
                }
            if (in_water(g.x, g.z)) f->goal = g;
        }
    }
    steer_to(f, f->goal, s->speed * (0.45f + 0.25f * sinf(f->age * 0.7f + idx)), 1.6f);
    if (sp_junk(f->sp)) {
        f->speed = 0;
        return;
    }
    // look for baits a few times a second
    if (fmodf(f->age + idx * 0.071f, 0.25f) >= DT) return;
    int best = -1;
    float best_score = 0;
    for (int a = 0; a < g_nang; a++) {
        Angler* A = &g_ang[a];
        if (!lure_in_water(A) || A->fish >= 0) continue;
        float d = v3_dist_xz(f->p, A->lure);
        // fish smell a bait from a fair way off; a twitch or a moving bait draws the hunters further
        float sense = 5.2f + (A->twitch_t < 1.2f ? 3.0f * s->chase : 0) + (A->move_t > 0 ? 4.0f * s->chase : 0) + (g_frenzy ? 3.0f : 0);
        if (d > sense) continue;
        // deep fish rarely rise to a float
        float rise = 1.0f - saturate((-f->p.y - 1.0f) * 0.35f);
        float sc = lure_appeal(f, A) * rise * (1.0f - d / sense) * (1.0f - saturate(f->spook));
        if (sc > best_score) {
            best_score = sc;
            best = a;
        }
    }
    if (best >= 0 && rng_f(&s_frng) < best_score * 1.6f) {
        // only one suitor at a time per bait; the boldest wins
        for (int k = 0; k < MAX_FISH; k++) {
            Fish* o = &g_fish[k];
            if (k != idx && o->live && o->lure == best && (o->state == F_NOTICE || o->state == F_INSPECT || o->state == F_NIBBLE || o->state == F_TAKE)) {
                // a hunter barges in on a moving bait; otherwise the nearer fish keeps it
                bool barge = s->chase > 0.8f && SPECIES[o->sp].chase < s->chase - 0.25f && (o->state == F_NOTICE || o->state == F_INSPECT) &&
                             (g_ang[best].move_t > 0 || g_ang[best].twitch_t < 1.5f);
                if (!barge && (o->state != F_NOTICE || v3_dist_xz(o->p, g_ang[best].lure) < v3_dist_xz(f->p, g_ang[best].lure))) return;
                o->state = F_CRUISE;
                o->lure = -1;
            }
        }
        f->state = F_NOTICE;
        f->lure = best;
        f->interest = 0.3f;
        f->timer = 8.0f;
    }
}

static void begin_take(Fish* f) {
    const Species* s = &SPECIES[f->sp];
    Angler* A = &g_ang[f->lure];
    f->state = F_TAKE;
    // big fish commit slowly, small ones snatch and spit
    f->timer = lerpf(0.62f, 0.98f, saturate((f->len - 15.0f) / 60.0f)) * (g_frenzy ? 0.9f : 1.0f) * (s->fight == FT_JUMPER ? 0.9f : 1.0f);
    if (sp_junk(f->sp)) f->timer = 1.3f;
    A->dip_v -= 3.4f;
    A->strike_t = 0;
    A->takes++;
    A->bites++;
    rumble(f->lure, 7);
    ring_add(A->lure, 0.9f, 0.9f, 0.7f, 0);
    fx_burst(FX_SPLASH, A->lure, 6, 1.1f, rgba(240, 248, 255, 210), 0.05f);
    sfx_play(SFX_SPLASH_SMALL, A->human ? 0.6f : 0.3f, 1.25f, pan_of(A->lure.x));
    // a bell on the rod tip, so nobody mistakes a rival's bite for their own
    if (A->human) sfx_play(SFX_RAIL_TING, 1.2f, 1.5f, pan_of(A->at.x));
}

static void think_bait(Fish* f, int idx) {
    const Species* s = &SPECIES[f->sp];
    if (f->lure < 0) {
        f->state = F_CRUISE;
        return;
    }
    Angler* A = &g_ang[f->lure];
    if (!lure_in_water(A) || (A->fish >= 0 && A->fish != idx)) {
        f->state = F_CRUISE;
        f->lure = -1;
        return;
    }
    V3 L = A->lure;
    float d = v3_dist_xz(f->p, L);
    f->timer -= DT;
    switch (f->state) {
        case F_NOTICE:
            steer_to(f, L, d > 2.5f ? maxf(s->speed * 1.3f, 1.4f) : d > 1.2f ? maxf(s->speed, 0.8f) : s->speed * 0.55f, 3.2f);
            if (d < 0.75f) {
                f->state = F_INSPECT;
                f->timer = rng_range(&s_frng, 0.4f, 1.3f) * (1.0f + s->wary * 0.6f) * (g_frenzy ? 0.45f : 1.0f);
            }
            if (f->timer <= 0) {
                f->state = F_CRUISE;
                f->lure = -1;
                break;
            }
            // on its way, a fresher bait dropped right in its path wins it over
            for (int k = 0; k < g_nang; k++) {
                Angler* B = &g_ang[k];
                if (k == f->lure || !lure_in_water(B) || B->fish >= 0 || B->twitch_t > 1.0f) continue;
                float db = v3_dist_xz(f->p, B->lure);
                if (db < 2.4f && db < d * 0.5f && rng_f(&s_frng) < 0.08f) {
                    A->stolen++;
                    f->lure = k;
                    f->timer = 6.0f;
                    break;
                }
            }
            break;
        case F_INSPECT: {
            // hover nose-to-bait, drifting a little
            V3 hold = v3(L.x - sinf(f->yaw) * 0.32f, 0, L.z - cosf(f->yaw) * 0.32f);
            steer_to(f, L, d > 0.4f ? s->speed * 0.4f : 0.05f, 2.4f);
            f->p.x = approach(f->p.x, hold.x, 1.5f);
            f->p.z = approach(f->p.z, hold.z, 1.5f);
            // chasers pounce on a twitch, others lose interest if it never moves
            if (A->twitch_t < DT * 1.5f && rng_f(&s_frng) < s->chase * 0.7f) f->timer = 0;
            if (f->timer <= 0) {
                int max_n = g_frenzy ? 1 : (s->chase > 0.7f ? 1 : 3);
                f->nibbles = rng_int(&s_frng, max_n + 1);
                f->state = F_NIBBLE;
                f->timer = rng_range(&s_frng, 0.35f, 0.8f);
                if (f->nibbles == 0) begin_take(f);
            }
            break;
        }
        case F_NIBBLE:
            steer_to(f, L, 0.08f, 3.0f);
            f->p.x = approach(f->p.x, L.x - sinf(f->yaw) * 0.25f, 3.0f);
            f->p.z = approach(f->p.z, L.z - cosf(f->yaw) * 0.25f, 3.0f);
            if (f->timer <= 0) {
                if (f->nibbles > 0) {
                    // a nibble: the float bobs, nothing more
                    f->nibbles--;
                    A->dip_v -= rng_range(&s_frng, 0.7f, 1.2f);
                    A->bites++;
                    rumble(f->lure, 2);
                    ring_add(L, 0.35f, 0.6f, 0.45f, 0);
                    sfx_play(SFX_POP, 0.18f, 1.6f, pan_of(L.x));
                    f->timer = rng_range(&s_frng, 0.45f, 1.1f);
                    // the wary sometimes lose their nerve between nibbles
                    if (rng_f(&s_frng) < s->wary * 0.07f) {
                        f->state = F_CRUISE;
                        f->lure = -1;
                    }
                } else {
                    begin_take(f);
                }
            }
            break;
        case F_TAKE:
            // the bait goes down and away; the window closes when the fish feels the hook
            steer_to(f, v3(L.x + sinf(f->yaw) * 3, 0, L.z + cosf(f->yaw) * 3), s->speed * 0.9f, 1.0f);
            if (f->timer <= 0) {
                A->missed++;
                on_lost(f->lure, LOST_LATE);
                fish_release(idx, false);
                A->dip_v += 1.2f;
            }
            break;
        default: break;
    }
}

void fish_update(void) {
    for (int i = 0; i < MAX_FISH; i++) {
        Fish* f = &g_fish[i];
        if (!f->live) continue;
        f->age += DT;
        f->spook = maxf(0, f->spook - DT * 0.18f);
        switch (f->state) {
            case F_CRUISE: think_cruise(f, i); break;
            case F_NOTICE:
            case F_INSPECT:
            case F_NIBBLE:
            case F_TAKE: think_bait(f, i); break;
            case F_FLEE:
                f->timer -= DT;
                f->speed = approach(f->speed, SPECIES[f->sp].speed * 0.6f, 0.8f);
                if (f->timer <= 0) f->state = F_CRUISE;
                break;
            case F_LEAVE:
                f->speed = approach(f->speed, SPECIES[f->sp].speed * 1.4f, 1.0f);
                f->yaw = approach_angle(f->yaw, atan2f(f->p.x - 76.0f, f->p.z - 40.0f), 1.0f);
                if (f->p.z > WATER_Z1 + 2 || f->p.x < WATER_X0 - 2 || f->p.x > WATER_X1 + 2) f->live = false;
                break;
            case F_HOOKED:
            case F_LANDED: break;
        }
        if (f->state != F_HOOKED && f->state != F_LANDED) move_fish(f);
        // brief visitors move on
        if (f->life > 0 && f->age > f->life && (f->state == F_CRUISE || f->state == F_FLEE)) f->state = F_LEAVE;
        // what the anglers can read from the pier: shallow fish in clear water, never the channel's depths
        float wd = water_depth(f->p.x, f->p.z);
        float under = -f->p.y;
        f->vis = saturate(1.25f - under * 0.45f - wd * 0.12f) * (f->state == F_LANDED ? 0 : 1);
    }
    // keep the water stocked: replacements arrive from the open sea
    int live = fish_count();
    int want = g_frenzy ? 28 : 23;
    s_respawn_t -= DT;
    if (live < want && s_respawn_t <= 0) {
        spawn_species(pick_species(), true);
        s_respawn_t = g_frenzy ? 0.5f : rng_range(&s_frng, 1.0f, 2.4f);
    }
    // what a request asks for is never gone for long, so waiting for it is never just luck
    int asked = g_ladder && g_phase == PH_PLAY ? REQUESTS[g_stage].sp : -1;
    s_wanted_t = asked >= 0 && asked != SP_OLDONE && !count_of(asked) ? s_wanted_t + DT : 0;
    if (s_wanted_t > 4.0f) {
        s_wanted_t = 0;
        spawn_species(asked, false);
    }
    if (g_phase == PH_PLAY) {
        maybe_old_one();
        lonely_baits();
        drag_snags();
    }
    // surface signs: bait balls flicker, predators bust them, gulls take note
    s_hint_t -= DT;
    if (s_hint_t <= 0) {
        s_hint_t = g_frenzy ? 0.15f : 0.45f;
        for (int i = 0; i < MAX_FISH; i++) {
            Fish* f = &g_fish[i];
            if (!f->live || f->state == F_HOOKED || f->state == F_LANDED) continue;
            const Species* s = &SPECIES[f->sp];
            if (f->sp == SP_SPRAT && rng_f(&s_frng) < (g_frenzy ? 0.7f : 0.3f)) ring_add(v3(f->p.x, 0, f->p.z), 0.25f, 0.8f, 0.5f, 1);
            // in the frenzy the bait balls boil at the surface
            if (g_frenzy && (f->sp == SP_SPRAT || f->sp == SP_DAMSEL) && rng_f(&s_frng) < 0.35f)
                fx_burst(FX_SPLASH, v3(f->p.x, 0.04f, f->p.z), 3, 0.9f, rgba(236, 246, 255, 200), 0.035f);
            if (s->chase > 0.8f && s->power > 0.8f && rng_f(&s_frng) < (g_frenzy ? 0.25f : 0.03f)) {
                V3 p = v3(f->p.x, 0, f->p.z);
                ring_add(p, 1.2f, 1.1f, 0.6f, 0);
                fx_burst(FX_SPLASH, p, 8, 1.6f, rgba(240, 248, 255, 200), 0.06f);
            }
            if (s->rarity >= RAR_RARE && s->rarity != RAR_JUNK && rng_f(&s_frng) < 0.12f) ring_add(v3(f->p.x, 0, f->p.z), 0.7f, 1.4f, 0.35f, 1);
        }
    }
}

int fish_hints(Hint* out, int max) {
    int n = 0;
    for (int i = 0; i < MAX_FISH && n < max; i++) {
        Fish* f = &g_fish[i];
        if (!f->live || f->state == F_HOOKED || f->state == F_LANDED || sp_junk(f->sp)) continue;
        const Species* s = &SPECIES[f->sp];
        // visible fish, plus the big and rare ones that give themselves away at the surface
        float str = f->vis * (0.4f + f->grams * 0.0004f);
        if (s->rarity >= RAR_RARE) str += 0.5f;
        if (f->sp == SP_SPRAT) str *= 0.3f;
        if (str < 0.2f) continue;
        out[n].p = v3(f->p.x, 0, f->p.z);
        out[n].strength = str;
        out[n].fish = i;
        n++;
    }
    return n;
}
