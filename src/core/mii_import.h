// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_MII_IMPORT_H
#define PI_MII_IMPORT_H

#include "pebs.h"

// the console owner's own miis, read from the system mii database on nand and turned into
// pebs. only record fields are read (names, colours, part numbers, placement); every look
// is rebuilt from peb parts. tools/mii/mii.py is the host-side twin of this file.

#define MII_RECORD_SIZE 0x4A
#define MII_DB_SLOTS    100
#define MII_DB_MAX      MII_DB_SLOTS
#define MII_DB_SIZE     0x1F1E0      // the part its crc covers; the file itself is longer
#define MII_DB_PATH     "/shared2/menu/FaceLib/RFL_DB.dat"

// every field of the 0x4a byte record in bit order: id, name, bits, min, max, policy.
// MF_REJECT: out of range hides the mii (as on the wii). MF_CLAMP: forced into range.
// MF_WIDE: 32-bit ids and utf-16 names, decoded into their own MiiRecord members
#define MII_FIELDS(X)                                                                        \
    X(INVALID, invalid, 1, 0, 0, MF_REJECT) X(FEMALE, female, 1, 0, 1, 0)                     \
    X(BIRTH_MONTH, birth_month, 4, 0, 12, MF_CLAMP) X(BIRTH_DAY, birth_day, 5, 0, 31, MF_CLAMP) \
    X(FAV_COLOR, fav_color, 4, 0, 11, MF_REJECT) X(FAVORITE, favorite, 1, 0, 1, 0)            \
    X(NAME, name, 160, 0, 0, MF_WIDE)                                                         \
    X(HEIGHT, height, 8, 0, 127, MF_CLAMP) X(WEIGHT, weight, 8, 0, 127, MF_CLAMP)             \
    X(MII_ID, mii_id, 32, 0, 0, MF_WIDE) X(SYSTEM_ID, system_id, 32, 0, 0, MF_WIDE)           \
    X(FACE_SHAPE, face_shape, 3, 0, 7, 0) X(SKIN, skin, 3, 0, 5, MF_REJECT)                   \
    X(FACIAL_FEATURE, facial_feature, 4, 0, 11, MF_REJECT) X(U2, _u2, 3, 0, 7, 0)             \
    X(MINGLE_OFF, mingle_off, 1, 0, 1, 0) X(U3, _u3, 1, 0, 1, 0) X(DOWNLOADED, downloaded, 1, 0, 1, 0) \
    X(HAIR_TYPE, hair_type, 7, 0, 71, MF_REJECT) X(HAIR_COLOR, hair_color, 3, 0, 7, 0)        \
    X(HAIR_PART, hair_part, 1, 0, 1, 0) X(U4, _u4, 5, 0, 31, 0)                               \
    X(BROW_TYPE, brow_type, 5, 0, 23, MF_REJECT) X(U5, _u5, 1, 0, 1, 0)                       \
    X(BROW_ROT, brow_rot, 4, 0, 11, MF_CLAMP) X(U6, _u6, 6, 0, 63, 0)                         \
    X(BROW_COLOR, brow_color, 3, 0, 7, 0) X(BROW_SIZE, brow_size, 4, 0, 8, MF_CLAMP)          \
    X(BROW_Y, brow_y, 5, 3, 18, MF_CLAMP) X(BROW_X, brow_x, 4, 0, 12, MF_CLAMP)               \
    X(EYE_TYPE, eye_type, 6, 0, 47, MF_REJECT) X(U7, _u7, 2, 0, 3, 0)                         \
    X(EYE_ROT, eye_rot, 3, 0, 7, 0) X(EYE_Y, eye_y, 5, 0, 18, MF_CLAMP)                       \
    X(EYE_COLOR, eye_color, 3, 0, 5, MF_REJECT) X(U8, _u8, 1, 0, 1, 0)                        \
    X(EYE_SIZE, eye_size, 3, 0, 7, 0) X(EYE_X, eye_x, 4, 0, 12, MF_CLAMP) X(U9, _u9, 5, 0, 31, 0) \
    X(NOSE_TYPE, nose_type, 4, 0, 11, MF_REJECT) X(NOSE_SIZE, nose_size, 4, 0, 8, MF_CLAMP)   \
    X(NOSE_Y, nose_y, 5, 0, 18, MF_CLAMP) X(U10, _u10, 3, 0, 7, 0)                            \
    X(LIP_TYPE, lip_type, 5, 0, 23, MF_REJECT) X(LIP_COLOR, lip_color, 2, 0, 2, MF_REJECT)    \
    X(LIP_SIZE, lip_size, 4, 0, 8, MF_CLAMP) X(LIP_Y, lip_y, 5, 0, 18, MF_CLAMP)              \
    X(GLASSES_TYPE, glasses_type, 4, 0, 8, MF_REJECT) X(GLASSES_COLOR, glasses_color, 3, 0, 5, MF_REJECT) \
    X(U11, _u11, 1, 0, 1, 0) X(GLASSES_SIZE, glasses_size, 3, 0, 7, 0)                        \
    X(GLASSES_Y, glasses_y, 5, 0, 20, MF_CLAMP)                                               \
    X(MUSTACHE, mustache, 2, 0, 3, 0) X(BEARD, beard, 2, 0, 3, 0)                             \
    X(FACIAL_HAIR_COLOR, facial_hair_color, 3, 0, 7, 0)                                       \
    X(MUSTACHE_SIZE, mustache_size, 4, 0, 8, MF_CLAMP) X(MUSTACHE_Y, mustache_y, 5, 0, 16, MF_CLAMP) \
    X(MOLE, mole, 1, 0, 1, 0) X(MOLE_SIZE, mole_size, 4, 0, 8, MF_CLAMP)                      \
    X(MOLE_Y, mole_y, 5, 0, 30, MF_CLAMP) X(MOLE_X, mole_x, 5, 0, 16, MF_CLAMP) X(U12, _u12, 1, 0, 1, 0) \
    X(CREATOR, creator, 160, 0, 0, MF_WIDE)

#define MF_REJECT 1
#define MF_CLAMP  2
#define MF_WIDE   4

typedef enum {
#define MII_ENUM(id, name, bits, lo, hi, policy) MF_##id,
    MII_FIELDS(MII_ENUM)
#undef MII_ENUM
    MF_COUNT
} MiiFieldId;

typedef struct {
    u8   slot;                // 0..99 in the database
    u8   f[MF_COUNT];         // every narrow field, already clamped (MF_WIDE entries stay 0)
    u32  mii_id, system_id;
    u16  name16[10], creator16[10];
    char name[11];            // printable ascii: accents folded, kana and hangul romanized, else "Mii <slot+1>"
} MiiRecord;

typedef enum {
    MII_DB_OK, MII_DB_MISSING, MII_DB_DENIED, MII_DB_UNREADABLE, MII_DB_BAD_SIZE, MII_DB_BAD_MAGIC, MII_DB_BAD_CRC,
    MII_DB_STATUS_COUNT
} MiiDbStatus;

const char* mii_field_name(int id);
const char* mii_status_name(MiiDbStatus s);
u16  mii_crc16(const u8* data, int len);           // crc-16/xmodem, the database checksum

// one record; false for empty, deleted, flagged-invalid or out-of-range slots
bool mii_parse_record(const u8* rec, int slot, MiiRecord* out);
void mii_to_peb(const MiiRecord* m, Peb* out);
// the first MII_DB_SIZE bytes of an RFL_DB.dat: length, "RNOD" magic and crc must all hold
MiiDbStatus mii_check_db(const u8* data, int len);
int  mii_parse_db(const u8* data, int len, MiiRecord* out, int max);   // 0 unless mii_check_db passes

// reads MII_DB_PATH through isfs (no sd card involved). status is optional
int  mii_read_wii(MiiRecord* out, int max, MiiDbStatus* status);
// reads a database the player exported to the card: storage path RFL_DB.dat (sd: or usb:)
int  mii_read_card(MiiRecord* out, int max, MiiDbStatus* status);
// studio entry point: pebs from the console's miis, in slot order. 0 when there are none
int  mii_import_from_wii(Peb* out, int max);
MiiDbStatus mii_last_status(void);                 // why the last import found what it found

void mii_selftest(void);                           // in-memory checks, part of mode=miitest

#endif
