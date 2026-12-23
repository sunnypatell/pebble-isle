// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "save.h"
#include "app.h"
#include "storage.h"
#include "test.h"

#include <stddef.h>
#include <stdio.h>

#define SAVE_MAGIC 0x50424c45u   // "PBLE"
#define SAVE_VERSION 3
#define SAVE_FILE STORAGE_OWNER
#define SAVE_BACKUP "save.bak"
#define SAVE_UNREAD "save.old"

SaveData g_save;
static bool s_from_backup, s_kept;
static u32 s_erased;

static u32 crc32(const void* data, size_t n) {
    const u8* p = data;
    u32 c = 0xffffffffu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1)));
    }
    return ~c;
}

static u32 checksum(const SaveData* s) { return crc32(s, offsetof(SaveData, crc)); }

static void defaults(void) {
    memset(&g_save, 0, sizeof g_save);
    g_save.magic = SAVE_MAGIC;
    g_save.version = SAVE_VERSION;
    g_save.music_vol = 8;
    g_save.sfx_vol = 9;
    g_save.rumble = 1;
    // a small starter roster so the game is playable straight away
    g_save.roster_count = 4;
    for (int i = 0; i < 4; i++) peb_random(&g_save.roster[i], 101 + i * 7);
    // the author's own character leads a fresh roster
    g_save.roster[0] = *peb_owner();
    for (int i = 0; i < RECORD_MAX; i++) g_save.record[i] = -1;
}

static void terminate(char* s, size_t n) {
    s[n - 1] = 0;
    // anything that is not printable latin-1 would index outside the font
    for (size_t i = 0; s[i]; i++)
        if ((u8)s[i] < 0x20 || (u8)s[i] == 0x7f) s[i] = '?';
}

// a file can pass the checksum and still hold values this build must not trust (an older
// build with more options, a hand-edited file): force every field into range
static void sanitize(SaveData* s) {
    if (s->roster_count > ROSTER_MAX) s->roster_count = ROSTER_MAX;
    for (int i = 0; i < ROSTER_MAX; i++) peb_sanitize(&s->roster[i]);
    for (int i = 0; i < RECORD_MAX; i++) {
        terminate(s->record_id[i], sizeof s->record_id[0]);
        if (!s->record_id[i][0]) s->record[i] = -1;
    }
    for (int i = 0; i < MEDAL_SLOTS; i++) {
        terminate(s->medal_id[i], sizeof s->medal_id[0]);
        if (s->medal[i] > 4 || !s->medal_id[i][0]) s->medal[i] = 0;
    }
    for (int i = 0; i < BLOB_SLOTS; i++) terminate(s->blob_id[i], sizeof s->blob_id[0]);
    if (s->music_vol > 10) s->music_vol = 10;
    if (s->sfx_vol > 10) s->sfx_vol = 10;
    s->rumble = s->rumble ? 1 : 0;
    s->steady = s->steady ? 1 : 0;
    if (s->colors >= SIGHT_COUNT) s->colors = SIGHT_STANDARD;
}

static bool try_load(const char* name, SaveData* out) {
    int n = storage_read(name, out, sizeof *out);
    if (n != (int)sizeof *out) return false;
    if (out->magic != SAVE_MAGIC || out->version != SAVE_VERSION) return false;
    if (out->crc != checksum(out)) return false;
    sanitize(out);
    return true;
}

void save_load(void) {
    static SaveData tmp;
    s_from_backup = s_kept = false;
    if (try_load(SAVE_FILE, &tmp)) { g_save = tmp; return; }
    // missing, cut short, corrupt or from a later version: nothing the card holds is written over
    s_from_backup = try_load(SAVE_BACKUP, &tmp);
    s_kept = storage_keep(SAVE_FILE, SAVE_UNREAD) || (!s_from_backup && storage_keep(SAVE_BACKUP, SAVE_UNREAD));
    if (s_from_backup) {
        g_save = tmp;
        test_log("save: main file unusable, restored from backup");
        return;
    }
    defaults();
}

_Static_assert(sizeof(SaveData) <= STORAGE_MAX, "the save file must fit a storage job");

bool save_commit(void) {
    g_save.magic = SAVE_MAGIC;
    g_save.version = SAVE_VERSION;
    g_save.crc = checksum(&g_save);
    return storage_write_safe(SAVE_FILE, SAVE_BACKUP, &g_save, sizeof g_save);
}

void save_reset(void) {
    static const char* const OLDER[] = {SAVE_BACKUP, SAVE_UNREAD, SAVE_STAGES, SAVE_STAGES_UNREAD};
    // someone who needs a steady camera or other colors still does with the medals gone
    static SaveData was;
    was = g_save;
    defaults();
    g_save.music_vol = was.music_vol;
    g_save.sfx_vol = was.sfx_vol;
    g_save.rumble = was.rumble;
    g_save.steady = was.steady;
    g_save.colors = was.colors;
    // first: a card that was out for a moment only answers again after a write
    save_commit();
    for (int i = 0; i < ARRAY_LEN(OLDER); i++) storage_remove(OLDER[i]);
    s_erased++;
}

bool save_available(void) { return storage_available(); }
bool save_card(void) { return storage_mounted(); }
bool save_busy(void) { return storage_busy(); }
bool save_restored_from_backup(void) { return s_from_backup; }
bool save_kept_unread(void) { return s_kept && !s_from_backup; }
u32  save_erased(void) { return s_erased; }

int save_record(const char* id) {
    for (int i = 0; i < RECORD_MAX; i++)
        if (!strncmp(g_save.record_id[i], id, sizeof g_save.record_id[0])) return g_save.record[i];
    return -1;
}

bool save_submit_record(const char* id, int score) {
    if (score <= 0) return false;   // nothing cleared is not a best
    int slot = -1;
    for (int i = 0; i < RECORD_MAX && slot < 0; i++)
        if (!strncmp(g_save.record_id[i], id, sizeof g_save.record_id[0])) slot = i;
    for (int i = 0; i < RECORD_MAX && slot < 0; i++)
        if (!g_save.record_id[i][0]) slot = i;
    if (slot < 0) return false;
    if (g_save.record_id[slot][0] && g_save.record[slot] >= score) return false;
    snprintf(g_save.record_id[slot], sizeof g_save.record_id[0], "%s", id);
    g_save.record[slot] = score;
    return true;
}

void* save_game_blob(const char* id) {
    static u8 spare[GAME_BLOB_SIZE];
    for (int i = 0; i < BLOB_SLOTS; i++)
        if (!strncmp(g_save.blob_id[i], id, sizeof g_save.blob_id[0])) return g_save.blob[i];
    for (int i = 0; i < BLOB_SLOTS; i++)
        if (!g_save.blob_id[i][0]) {
            snprintf(g_save.blob_id[i], sizeof g_save.blob_id[0], "%s", id);
            memset(g_save.blob[i], 0, GAME_BLOB_SIZE);
            return g_save.blob[i];
        }
    // every slot taken by other ids: hand out scratch so the caller still has valid memory
    memset(spare, 0, sizeof spare);
    return spare;
}

// mode=savetest: every way a save file can be wrong must end in a playable, in-range state
void save_selftest(void) {
    static SaveData good, raw;
    static u8 junk[sizeof(SaveData) + 64];

    storage_remove(SAVE_FILE);
    storage_remove(SAVE_BACKUP);
    save_load();
    test_expect(g_save.roster_count == 4 && g_save.music_vol == 8, "no file: defaults");

    g_save.plays = 41;
    snprintf(g_save.roster[0].name, sizeof g_save.roster[0].name, "Sunny");
    test_expect(save_submit_record("toss", 1234), "record accepted");
    u8* blob = save_game_blob("reel");
    blob[0] = 7; blob[GAME_BLOB_SIZE - 1] = 9;
    test_expect(save_commit() && storage_flush() && save_available(), "commit reaches the card");
    good = g_save;
    memset(&g_save, 0xa5, sizeof g_save);
    save_load();
    test_expect(!memcmp(&g_save, &good, sizeof good), "round trip is exact");
    test_expect(save_record("toss") == 1234 && ((u8*)save_game_blob("reel"))[0] == 7, "record and game data survive");

    // second commit makes the first one the backup
    g_save.plays = 42;
    save_commit();

    // cut short, as if power was lost mid-write
    storage_read(SAVE_FILE, &raw, sizeof raw);
    storage_write(SAVE_FILE, &raw, sizeof raw / 2);
    save_load();
    test_expect(g_save.plays == 41 && save_restored_from_backup(), "truncated file: backup used (plays %u)", (unsigned)g_save.plays);

    // one flipped bit with the header intact
    raw.plays ^= 0x10;
    storage_write(SAVE_FILE, &raw, sizeof raw);
    save_load();
    test_expect(g_save.plays == 41, "bit flip: checksum rejects it");

    // noise, and noise with a believable header
    for (size_t i = 0; i < sizeof junk; i++) junk[i] = (u8)(i * 131 + 17);
    storage_write(SAVE_FILE, junk, sizeof junk);
    storage_write(SAVE_BACKUP, junk, 37);
    save_load();
    test_expect(g_save.roster_count == 4 && g_save.plays == 0, "garbage in both files: defaults");

    // a file that passes the checksum but carries out-of-range values
    memset(&raw, 0xff, sizeof raw);
    raw.magic = SAVE_MAGIC;
    raw.version = SAVE_VERSION;
    raw.crc = checksum(&raw);
    storage_write(SAVE_FILE, &raw, sizeof raw);
    save_load();
    bool ok = g_save.roster_count <= ROSTER_MAX && g_save.music_vol <= 10 && g_save.sfx_vol <= 10;
    for (int i = 0; i < ROSTER_MAX && ok; i++) {
        const Peb* p = &g_save.roster[i];
        ok = p->name[sizeof p->name - 1] == 0 && p->skin < PEB_SKINS && p->outfit < PEB_OUTFITS && p->body < PEB_BODIES &&
             p->eyes < PEB_EYES && p->brows < PEB_BROWS && p->mouth < PEB_MOUTHS && p->hair < PEB_HAIRS &&
             p->hair_color < PEB_HAIR_COLORS && p->hat < PEB_HATS;
    }
    for (int i = 0; i < MEDAL_SLOTS && ok; i++) ok = g_save.medal[i] <= 4;
    test_expect(ok, "valid checksum, hostile values: everything forced into range");

    // an older layout must not be read as the current one
    raw.version = SAVE_VERSION - 1;
    raw.crc = checksum(&raw);
    storage_write(SAVE_FILE, &raw, sizeof raw);
    storage_remove(SAVE_BACKUP);
    save_load();
    test_expect(g_save.version == SAVE_VERSION && g_save.roster_count == 4, "older version: fresh defaults");

    // someone went back to this version: what the later one wrote must outlive any number of saves
    raw.version = SAVE_VERSION + 1;
    raw.crc = checksum(&raw);
    storage_write(SAVE_FILE, &raw, sizeof raw);
    save_load();
    bool told = save_kept_unread();
    for (int i = 0; i < 3; i++) { g_save.plays++; save_commit(); storage_flush(); }
    test_expect(told && storage_read(SAVE_UNREAD, junk, sizeof junk) == (int)sizeof raw && !memcmp(junk, &raw, sizeof raw),
                "later version: kept as " SAVE_UNREAD);

    // power lost between the two renames of a save
    storage_remove(SAVE_FILE);
    storage_write(SAVE_FILE ".tmp", &good, sizeof good);
    save_load();
    test_expect(!memcmp(&g_save, &good, sizeof good) && !save_restored_from_backup(), "half-done swap: finished, nothing lost");

    save_reset();
    test_expect(!storage_read(SAVE_UNREAD, junk, sizeof junk) && !storage_read(SAVE_BACKUP, junk, sizeof junk), "erased: no older copy left");
    save_load();
    test_expect(g_save.plays == 0 && save_record("toss") == -1, "erased: starts over");

    storage_remove(SAVE_FILE);
    save_load();
    test_log("save: selftest finished, %u byte file", (unsigned)sizeof(SaveData));
    test_finish(true, NULL);
}

static void selftest_enter(void) { save_selftest(); }
const Scene scene_savetest = {"savetest", selftest_enter, NULL, NULL, NULL};
