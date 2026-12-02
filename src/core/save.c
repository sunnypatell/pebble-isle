// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "save.h"
#include "test.h"

#include <stdio.h>

#define SAVE_MAGIC 0x50424c45u   // "PBLE"
#define SAVE_VERSION 2

SaveData g_save;

static void defaults(void) {
    memset(&g_save, 0, sizeof g_save);
    g_save.magic = SAVE_MAGIC;
    g_save.version = SAVE_VERSION;
    g_save.music_vol = 8;
    g_save.sfx_vol = 9;
    // a small starter roster so the game is playable straight away
    g_save.roster_count = 4;
    for (int i = 0; i < 4; i++) peb_random(&g_save.roster[i], 101 + i * 7);
    for (int i = 0; i < RECORD_MAX; i++) g_save.record[i] = -1;
}

void save_load(void) {
    SaveData tmp;
    int n = storage_read("save.dat", &tmp, sizeof tmp);
    if (n == (int)sizeof tmp && tmp.magic == SAVE_MAGIC && tmp.version == SAVE_VERSION && tmp.roster_count <= ROSTER_MAX) {
        g_save = tmp;
        return;
    }
    defaults();
}

void save_commit(void) { storage_write("save.dat", &g_save, sizeof g_save); }

void save_reset(void) {
    defaults();
    save_commit();
}

int save_record(const char* id) {
    for (int i = 0; i < RECORD_MAX; i++)
        if (!strncmp(g_save.record_id[i], id, sizeof g_save.record_id[0])) return g_save.record[i];
    return -1;
}

bool save_submit_record(const char* id, int score) {
    if (score < 0) return false;
    int slot = -1;
    for (int i = 0; i < RECORD_MAX && slot < 0; i++)
        if (!strncmp(g_save.record_id[i], id, sizeof g_save.record_id[0])) slot = i;
    for (int i = 0; i < RECORD_MAX && slot < 0; i++)
        if (!g_save.record_id[i][0]) slot = i;
    if (slot < 0) return false;
    if (g_save.record_id[slot][0] && g_save.record[slot] >= score) return false;
    snprintf(g_save.record_id[slot], sizeof g_save.record_id[0], "%s", id);
    g_save.record[slot] = score;
    save_commit();
    return true;
}
