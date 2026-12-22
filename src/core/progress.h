// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_PROGRESS_H
#define PI_PROGRESS_H

#include "game.h"

// the replay loop: medals per game feed stars, stars unlock studio items.
//   bronze   = win a match against easy cpus (or hit the bronze solo target)
//   silver   = win against normal cpus      (or the silver target)
//   gold     = win against hard cpus        (or the gold target)
//   platinum = hit the game's pro target with MatchResult.record_score
// each medal level is worth one star per game, so 5 games x 4 = 20 stars.

typedef enum { MEDAL_NONE, MEDAL_BRONZE, MEDAL_SILVER, MEDAL_GOLD, MEDAL_PLATINUM } Medal;

Medal progress_medal(const char* game_id);
int   progress_stars(void);
int   progress_max_stars(void);
// score needed for a medal level in solo/record terms (-1 = not score-based for that level)
int   progress_target(const char* game_id, Medal m);

// call once per finished match (any mode), then save. updates the medals in g_save and returns the
// best newly earned one for a human, or MEDAL_NONE
Medal progress_report(const GameDef* g, const MatchSetup* s, const MatchResult* r);

// studio unlocks. kind is one of the categories below; locked items show a lock and their star cost
typedef enum { UNLOCK_HAT, UNLOCK_HAIR, UNLOCK_OUTFIT, UNLOCK_EYES, UNLOCK_MOUTH, UNLOCK_KIND_COUNT } UnlockKind;
int  progress_unlock_cost(UnlockKind kind, int index);   // stars needed, 0 = always available
bool progress_unlocked(UnlockKind kind, int index);
// items unlocked by the most recent progress_report (for a "new in peb studio!" toast)
int  progress_new_unlocks(UnlockKind* kinds, int* indices, int max);

// consistent medal art for every screen
void progress_draw_medal(Medal m, float cx, float cy, float size, float shine_t);
const char* progress_medal_name(Medal m);

#endif
