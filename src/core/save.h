// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_SAVE_H
#define PI_SAVE_H

#include "pebs.h"

#define ROSTER_MAX 12
#define RECORD_MAX 8
#define MEDAL_SLOTS 8

typedef struct {
    u32  magic, version;
    u8   roster_count;
    Peb  roster[ROSTER_MAX];         // the player's saved pebs (studio edits these)
    char record_id[RECORD_MAX][12];
    s32  record[RECORD_MAX];
    u8   music_vol, sfx_vol;         // 0..10
    u32  plays, party_runs;
    u8   trophies[ROSTER_MAX];       // party wins per roster peb
    char medal_id[MEDAL_SLOTS][12];  // see progress.h
    u8   medal[MEDAL_SLOTS];
} SaveData;

extern SaveData g_save;

void save_load(void);                // loads sd:/pebble/save.dat or creates defaults
void save_commit(void);              // writes it back (atomic)
void save_reset(void);               // factory defaults, committed (options "erase save")
int  save_record(const char* game_id);              // best score or -1
bool save_submit_record(const char* game_id, int score);  // true = new record (committed)

#endif
