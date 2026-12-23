// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "progress.h"
#include "draw2d.h"
#include "save.h"
#include "test.h"

#include <stdio.h>

// solo/record score targets per game: bronze, silver, gold, platinum (-1 = win-based only)
typedef struct { const char* id; int target[4]; } Targets;
static const Targets TARGETS[] = {
    {"paint",  {-1, -1, -1, 13}},        // solo ladder stages cleared, of 15
    {"bumper", {-1, -1, -1, 3000}},
    {"toss",   {4000, 8000, 12000, 15000}},   // solo ladder run total
    {"glide",  {-1, -1, -1, 530000}},    // 600000 - finish ms: platinum is a 70 s solo run
    {"spot",   {4, 8, 14, 20}},          // solo stages cleared, of 20
    {"puck",   {3, 6, 9, 12}},           // solo ladder opponents beaten, of 12
    {"skiff",  {3, 6, 10, 16}},          // solo missions cleared, of 20
    {"beat",   {3, 6, 9, 12}},           // solo ladder stages cleared, of 12
    {"bocce",  {4, 8, 12, 15}},          // solo trick-shot stages cleared, of 15
    {"rapids", {6, 15, 27, 34}},         // solo ladder medal points, of 36
    {"reel",   {3, 6, 9, 12}},           // solo requests filled, of 12
};

// star costs for locked studio items, indexed from the top of each category
// (the character art orders options so the most coveted ones come last)
static const u8 HAT_COST[PEB_HATS]          = {0, 0, 0, 0, 0, 0, 2, 5, 9, 14};
static const u8 HAIR_COST[PEB_HAIRS]        = {0, 0, 0, 0, 0, 0, 0, 3, 7, 12};
static const u8 OUTFIT_COST[PEB_OUTFITS]    = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 10};
static const u8 EYES_COST[PEB_EYES]         = {0, 0, 0, 0, 0, 0, 6, 16};
static const u8 MOUTH_COST[PEB_MOUTHS]      = {0, 0, 0, 0, 0, 11};

static UnlockKind s_new_kind[16];
static int s_new_idx[16], s_new_count;

static const Targets* targets_for(const char* id) {
    for (int i = 0; i < ARRAY_LEN(TARGETS); i++)
        if (!strcmp(TARGETS[i].id, id)) return &TARGETS[i];
    return NULL;
}

static int medal_slot(const char* id, bool create) {
    for (int i = 0; i < MEDAL_SLOTS; i++)
        if (!strncmp(g_save.medal_id[i], id, sizeof g_save.medal_id[0])) return i;
    if (!create) return -1;
    for (int i = 0; i < MEDAL_SLOTS; i++)
        if (!g_save.medal_id[i][0]) {
            snprintf(g_save.medal_id[i], sizeof g_save.medal_id[0], "%s", id);
            return i;
        }
    return -1;
}

Medal progress_medal(const char* id) {
    int s = medal_slot(id, false);
    return s < 0 ? MEDAL_NONE : (Medal)g_save.medal[s];
}

int progress_stars(void) {
    int n = 0;
    for (int i = 0; i < MEDAL_SLOTS; i++) n += g_save.medal[i];
    return n;
}

int progress_max_stars(void) { return g_game_count * 4; }

int progress_target(const char* id, Medal m) {
    const Targets* t = targets_for(id);
    return (t && m >= MEDAL_BRONZE) ? t->target[m - 1] : -1;
}

void progress_catch_up(void) {
    // v1.0.0 also kept the points of a won match here: a solo run is always whole stages of 200
    for (int i = 0; i < RECORD_MAX; i++)
        if (!strcmp(g_save.record_id[i], "bumper") && g_save.record[i] % 200 > 0) {
            test_log("progress: bumper record %d was no solo run", (int)g_save.record[i]);
            g_save.record[i] = -1;
        }
    for (int i = 0; i < ARRAY_LEN(TARGETS); i++) {
        int rec = save_record(TARGETS[i].id), m = 3;
        while (m >= 0 && (TARGETS[i].target[m] < 0 || rec < TARGETS[i].target[m])) m--;
        int slot = m < 0 ? -1 : medal_slot(TARGETS[i].id, true);
        if (slot < 0 || g_save.medal[slot] > m) continue;
        test_log("progress: %s record %d now earns medal %d", TARGETS[i].id, rec, m + 1);
        g_save.medal[slot] = (u8)(m + 1);
    }
}

static const u8* cost_table(UnlockKind k, int* n) {
    switch (k) {
        case UNLOCK_HAT: *n = PEB_HATS; return HAT_COST;
        case UNLOCK_HAIR: *n = PEB_HAIRS; return HAIR_COST;
        case UNLOCK_OUTFIT: *n = PEB_OUTFITS; return OUTFIT_COST;
        case UNLOCK_EYES: *n = PEB_EYES; return EYES_COST;
        case UNLOCK_MOUTH: *n = PEB_MOUTHS; return MOUTH_COST;
        default: *n = 0; return NULL;
    }
}

int progress_unlock_cost(UnlockKind k, int index) {
    int n;
    const u8* t = cost_table(k, &n);
    return (t && index >= 0 && index < n) ? t[index] : 0;
}

bool progress_unlocked(UnlockKind k, int index) {
    // test runs see everything so creators and showcases can exercise every option
    return test_active() || progress_unlock_cost(k, index) <= progress_stars();
}

int progress_new_unlocks(UnlockKind* kinds, int* indices, int max) {
    int n = s_new_count < max ? s_new_count : max;
    for (int i = 0; i < n; i++) { kinds[i] = s_new_kind[i]; indices[i] = s_new_idx[i]; }
    return n;
}

Medal progress_report(const GameDef* g, const MatchSetup* s, const MatchResult* r) {
    int place[MAX_PLAYERS];
    match_places(r, s->count, place);
    bool vs_cpu = false, human_won = false;
    for (int i = 0; i < s->count; i++) {
        if (!s->human[i]) vs_cpu = true;
        if (s->human[i] && place[i] == 1) human_won = true;
    }
    Medal earned = MEDAL_NONE;
    // win-based medals need at least one cpu rival and a human in first place
    if (vs_cpu && human_won) earned = (Medal)(MEDAL_BRONZE + clampi(s->cpu_skill, 0, 2));
    // score-based medals
    const Targets* t = targets_for(g->id);
    if (t && r->record_score >= 0)
        for (int m = 3; m >= 0; m--)
            if (t->target[m] >= 0 && r->record_score >= t->target[m]) {
                if (m + 1 > (int)earned) earned = (Medal)(m + 1);
                break;
            }

    int before_stars = progress_stars();
    int slot = medal_slot(g->id, earned != MEDAL_NONE);
    Medal prev = slot >= 0 ? (Medal)g_save.medal[slot] : MEDAL_NONE;
    s_new_count = 0;
    if (slot < 0 || earned <= prev) {
        test_log("progress: %s earned=%d prev=%d (no change)", g->id, earned, prev);
        return MEDAL_NONE;
    }
    g_save.medal[slot] = earned;
    int after_stars = progress_stars();
    for (int k = 0; k < UNLOCK_KIND_COUNT; k++) {
        int n;
        const u8* tab = cost_table((UnlockKind)k, &n);
        for (int i = 0; i < n && s_new_count < ARRAY_LEN(s_new_idx); i++)
            if (tab[i] > before_stars && tab[i] <= after_stars) {
                s_new_kind[s_new_count] = (UnlockKind)k;
                s_new_idx[s_new_count++] = i;
            }
    }
    test_log("progress: %s new medal %d (stars %d -> %d, %d unlocks)", g->id, earned, before_stars, after_stars, s_new_count);
    return earned;
}

const char* progress_medal_name(Medal m) {
    static const char* names[] = {"", "Bronze", "Silver", "Gold", "Platinum"};
    return names[m <= MEDAL_PLATINUM ? m : 0];
}

// a slice of a disc between two verticals, for light passing over it
static void disc_band(float cx, float cy, float r, float x0, float x1, GXColor c) {
    x0 = clampf(x0, -r, r); x1 = clampf(x1, -r, r);
    if (x1 - x0 < 0.5f) return;
    enum { N = 5 };
    float xy[N * 4];
    for (int i = 0; i < N; i++) {
        float x = lerpf(x0, x1, (float)i / (N - 1)), h = sqrtf(maxf(0, r * r - x * x));
        xy[i * 2] = cx + x; xy[i * 2 + 1] = cy - h;
        xy[(2 * N - 1 - i) * 2] = cx + x; xy[(2 * N - 1 - i) * 2 + 1] = cy + h;
    }
    d2_poly(xy, 2 * N, c);
}

void progress_draw_medal(Medal m, float cx, float cy, float s, float shine_t) {
    static const u32 face[5] = {0xd6dbe6, 0xd58a4e, 0xd3dae4, 0xffcf46, 0xbdeefb};
    static const u32 rim[5] = {0xaab1c2, 0x9a5524, 0x8c98aa, 0xc48a08, 0x4fa6c8};
    float r = s * 0.5f;
    if (m == MEDAL_NONE) {
        d2_circle(cx, cy, r, rgba(255, 255, 255, 60));
        d2_ring(cx, cy, r * 0.86f, r * 0.12f, 0, TAU_F, rgba(255, 255, 255, 110));
        return;
    }
    // two ribbon bands crossing behind the disc, each with a paler stripe down its middle
    GXColor rib = m == MEDAL_PLATINUM ? rgb(104, 84, 204) : rgb(206, 62, 72), f = hexc(face[m]), e = hexc(rim[m]);
    for (int i = -1; i <= 1; i += 2) {
        GXColor c = i < 0 ? color_scale(rib, 0.74f) : rib;
        float band[8] = {cx + i * r * 0.78f, cy - r * 1.5f, cx + i * r * 0.28f, cy - r * 1.5f, cx - i * r * 0.22f, cy - r * 0.5f, cx + i * r * 0.28f, cy - r * 0.5f};
        float mid[8] = {cx + i * r * 0.59f, cy - r * 1.5f, cx + i * r * 0.47f, cy - r * 1.5f, cx - i * r * 0.03f, cy - r * 0.5f, cx + i * r * 0.09f, cy - r * 0.5f};
        d2_poly(band, 4, c);
        if (s > 24) d2_poly(mid, 4, color_lerp(c, WHITE, 0.55f));
    }
    // struck metal: a bright rim lit from the upper left, a recessed face, the star standing out of it
    d2_circle(cx, cy + s * 0.045f, r, rgba(0, 10, 30, 70));
    d2_circle_grad_at(cx, cy, r, cx - r * 0.35f, cy - r * 0.45f, color_lerp(f, WHITE, 0.55f), e);
    d2_circle_grad_at(cx, cy, r * 0.8f, cx + r * 0.2f, cy + r * 0.3f, f, color_lerp(f, e, 0.55f));
    d2_star(cx + r * 0.02f, cy + r * 0.05f, r * 0.54f, 0, color_scale(e, 0.82f));
    d2_star(cx, cy, r * 0.52f, 0, color_lerp(f, WHITE, 0.62f));
    float sh = fmodf(shine_t * 0.5f, 1.8f);
    if (sh < 1 && s > 24) {
        float x = lerpf(-1.3f, 1.3f, ease_in_out(sh)) * r;
        disc_band(cx, cy, r * 0.97f, x - r * 0.2f, x + r * 0.12f, rgba(255, 255, 255, 90));
        disc_band(cx, cy, r * 0.97f, x + r * 0.2f, x + r * 0.28f, rgba(255, 255, 255, 60));
    }
}
