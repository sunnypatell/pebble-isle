// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_MII_IMPORT_H
#define PI_MII_IMPORT_H

#include "pebs.h"

// the console owner's own miis, turned into pebs. only the record fields are read
// (names, colors, body, part numbers); every look is rebuilt from peb parts.

#define MII_RECORD_SIZE 0x4A
#define MII_DB_MAX 100

typedef struct {
    bool valid;
    bool female;
    char name[11];          // ascii best effort
    u8 fav_color;           // 0..11
    u8 height, weight;      // 0..127
    u8 face_shape, skin, facial_feature;
    u8 hair_type, hair_color, hair_part;
    u8 brow_type, eye_type, mouth_type;
    u8 glasses_type, mustache, beard;
    u32 mii_id;
} MiiRecord;

// parses one 0x4A byte record (big-endian bit fields); false for empty or invalid slots
bool mii_parse_record(const u8* rec, MiiRecord* out);
void mii_to_peb(const MiiRecord* m, Peb* out);
// parses an RFL_DB.dat image ("RNOD" + 100 records). returns pebs written
int  mii_parse_db(const u8* data, int len, Peb* out, int max);
// reads /shared2/menu/FaceLib/RFL_DB.dat from nand. 0 when there are none (e.g. dolphin)
int  mii_import_from_wii(Peb* out, int max);
// builds synthetic records from the documented layout and checks the parser (autotest)
void mii_selftest(void);

#endif
