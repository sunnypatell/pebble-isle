// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "game.h"

#ifdef ONLY_GAME
extern const GameDef ONLY_GAME;
const GameDef* const g_games[] = {&ONLY_GAME};
#else
extern const GameDef game_paint, game_bumper, game_toss, game_glide, game_spot, game_puck, game_skiff, game_beat, game_bocce, game_rapids,
    game_reel;
const GameDef* const g_games[] = {&game_paint, &game_bumper, &game_toss, &game_glide, &game_spot, &game_puck, &game_skiff, &game_beat,
                                  &game_bocce, &game_rapids, &game_reel};
#endif
const int g_game_count = ARRAY_LEN(g_games);

const GameDef* game_find(const char* id) {
    for (int i = 0; i < g_game_count; i++)
        if (id && !strcmp(g_games[i]->id, id)) return g_games[i];
    return NULL;
}

static int variant_total(const GameDef* g) {
    int n = 0;
    while (g->variants && g->variants[n].name && n < 16) n++;
    return n;
}

bool game_variant_fits(const GameDef* g, int v, int count) {
    if (v < 0 || v >= variant_total(g)) return false;
    const GameVariant* gv = &g->variants[v];
    return count >= gv->min_players && count <= gv->max_players;
}

int game_variant_next(const GameDef* g, int want, int dir, int count) {
    int n = variant_total(g);
    for (int k = 0; k < n; k++) {
        int v = ((want + k * (dir < 0 ? -1 : 1)) % n + n) % n;
        if (game_variant_fits(g, v, count)) return v;
    }
    return -1;
}

int game_variant_choices(const GameDef* g, int count) {
    int c = 0;
    for (int v = 0; v < variant_total(g); v++) c += game_variant_fits(g, v, count);
    return c;
}

void match_places(const MatchResult* r, int count, int place[MAX_PLAYERS]) {
    for (int i = 0; i < MAX_PLAYERS; i++) {
        place[i] = 1;
        if (i >= count) { place[i] = 0; continue; }
        for (int j = 0; j < count; j++)
            if (r->score[j] > r->score[i]) place[i]++;
    }
}
