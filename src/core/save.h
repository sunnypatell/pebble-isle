// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_SAVE_H
#define PI_SAVE_H

#include "pebs.h"

#define ROSTER_MAX 12
#define RECORD_MAX 16
#define MEDAL_SLOTS 16
#define BLOB_SLOTS 16
#define GAME_BLOB_SIZE 64
// sky hoops keeps its stages in a file of their own: they outgrew a blob
#define SAVE_STAGES "glide_ladder.dat"
#define SAVE_STAGES_UNREAD "glide_ladder.old"

typedef struct {
    u32  magic, version;
    u8   roster_count;
    Peb  roster[ROSTER_MAX];         // the player's saved pebs (studio edits these)
    char record_id[RECORD_MAX][12];
    s32  record[RECORD_MAX];
    u8   music_vol, sfx_vol;         // 0..10
    u8   rumble;                     // 0 off, 1 on
    u32  plays, party_runs;
    u8   trophies[ROSTER_MAX];       // party wins per roster peb
    char medal_id[MEDAL_SLOTS][12];  // see progress.h
    u8   medal[MEDAL_SLOTS];
    char blob_id[BLOB_SLOTS][12];    // see save_game_blob
    u8   blob[BLOB_SLOTS][GAME_BLOB_SIZE];
    // long-term hooks, indexed like medal_id: a skill rating per saved peb per game, stamps
    // (achievement bits) per game, and which how-to cards have been seen
    u16  skill[ROSTER_MAX][MEDAL_SLOTS];
    u16  stamps[MEDAL_SLOTS];
    u16  howto_seen;
    u32  play_seconds;
    u8   notices;                    // one-time notices already shown (bit flags)
    u8   steady;                     // 1: no camera shake, roll or zoom rush
    u8   colors;                     // SIGHT_*: seat colors for one kind of color vision
    u8   reserved[61];               // zero; lets small additions land without a version bump
    u32  crc;                        // over everything above; must stay the last field
} SaveData;

extern SaveData g_save;

// loads sd:/pebble/save.dat. a missing, cut-short or corrupt file falls back to the previous
// good save (save.bak), then to defaults, and every value is forced into range, so nothing
// read from the card can crash the game
void save_load(void);
// writes it back in the background: the old file becomes the backup only after the new one is
// fully on the card. false when there is nothing to write to
bool save_commit(void);
void save_reset(void);               // all that was earned or made is gone, older copies too. the options stay
u32  save_erased(void);              // how often that happened: what a game loaded before it is void
bool save_available(void);           // false without a card, or when it takes no more writes
bool save_card(void);                // there is a card, whatever became of the last save
bool save_busy(void);                // a save is still on its way: save_available tells how it went after that
bool save_restored_from_backup(void);   // the last load had to use the backup (worth telling the player once)
bool save_kept_unread(void);         // nothing on the card could be read: a fresh save, the old file is now save.old
int  save_record(const char* game_id);              // best score or -1
bool save_submit_record(const char* game_id, int score);  // true = new record; the caller commits

// GAME_BLOB_SIZE bytes of private storage per game (a fish log, a calibration offset). zero until
// written, never NULL. it is raw bytes from the card: validate what you read. save_commit to keep it
void* save_game_blob(const char* game_id);

void save_selftest(void);            // mode=savetest

#endif
