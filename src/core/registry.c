// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "game.h"

#ifdef ONLY_GAME
extern const GameDef ONLY_GAME;
const GameDef* const g_games[] = {&ONLY_GAME};
#else
extern const GameDef game_paint, game_bumper, game_toss, game_glide, game_spot, game_puck, game_skiff;
const GameDef* const g_games[] = {&game_paint, &game_bumper, &game_toss, &game_glide, &game_spot, &game_puck, &game_skiff};
#endif
const int g_game_count = ARRAY_LEN(g_games);

const GameDef* game_find(const char* id) {
    for (int i = 0; i < g_game_count; i++)
        if (id && !strcmp(g_games[i]->id, id)) return g_games[i];
    return NULL;
}

void match_places(const MatchResult* r, int count, int place[MAX_PLAYERS]) {
    for (int i = 0; i < MAX_PLAYERS; i++) {
        place[i] = 1;
        if (i >= count) { place[i] = 0; continue; }
        for (int j = 0; j < count; j++)
            if (r->score[j] > r->score[i]) place[i]++;
    }
}
