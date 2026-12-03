// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// mii import. record layout (0x4a bytes, big-endian, bit fields msb first) per wiibrew
// "Mii data", cross-checked against mii2studio's gen1_wii.ksy and a real wii remote mii
// block; the full field list is MII_FIELDS in mii_import.h. database per wiibrew
// "/shared2/menu/FaceLib/RFL_DB.dat":
//   0x00000 "RNOD", 100 records from 0x4 (all zero = empty slot)
//   0x01d00 "RNHD" mii parade (not read)
//   0x1f1de u16 crc-16/xmodem (poly 0x1021, init 0) of bytes 0..0x1f1dd
// part numbers were matched to peb parts by rendering every mii part (tools/mii/README note
// in docs/COMPATIBILITY.md); the tables below only target parts that need no unlock.
#include "mii_import.h"
#include "mem.h"
#include "progress.h"
#include "test.h"

#include <stddef.h>
#include <stdio.h>

typedef struct { const char* name; u8 bits, lo, hi, policy; } FieldDef;

static const FieldDef FIELDS[MF_COUNT] = {
#define MII_DEF(id, nm, bits, lo, hi, policy) {#nm, bits, lo, hi, policy},
    MII_FIELDS(MII_DEF)
#undef MII_DEF
};
#define MII_SUM(id, nm, bits, lo, hi, policy) +bits
_Static_assert(0 MII_FIELDS(MII_SUM) == MII_RECORD_SIZE * 8, "mii fields must cover the record");
#undef MII_SUM

const char* mii_field_name(int id) { return id >= 0 && id < MF_COUNT ? FIELDS[id].name : "?"; }

const char* mii_status_name(MiiDbStatus s) {
    static const char* N[MII_DB_STATUS_COUNT] = {"ok", "missing", "denied", "unreadable", "bad_size", "bad_magic", "bad_crc"};
    return (unsigned)s < MII_DB_STATUS_COUNT ? N[s] : "?";
}

u16 mii_crc16(const u8* d, int len) {
    u16 crc = 0;
    for (int i = 0; i < len; i++) {
        crc ^= (u16)(d[i] << 8);
        for (int k = 0; k < 8; k++) crc = (crc & 0x8000) ? (u16)((crc << 1) ^ 0x1021) : (u16)(crc << 1);
    }
    return crc;
}

static u32 get_bits(const u8* d, int pos, int n) {
    u32 v = 0;
    for (int i = 0; i < n; i++, pos++) v = v << 1 | ((d[pos >> 3] >> (7 - (pos & 7))) & 1);
    return v;
}

// ------------------------------------------------------------------ names

// latin-1 letters folded to ascii so names like "Zoé" survive the latin-only font
static const char* fold_latin(u16 c) {
    static const char* const L[0x60] = {
        " ", "!", "c", "L", "", "Y", "|", "S", "", "c", "a", "<", "", "-", "r", "",   // a0
        "", "", "2", "3", "", "u", "P", ".", "", "1", "o", ">", "", "", "", "?",      // b0
        "A", "A", "A", "A", "A", "A", "Ae", "C", "E", "E", "E", "E", "I", "I", "I", "I", // c0
        "D", "N", "O", "O", "O", "O", "O", "x", "O", "U", "U", "U", "U", "Y", "Th", "ss", // d0
        "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i", // e0
        "d", "n", "o", "o", "o", "o", "o", "", "o", "u", "u", "u", "u", "y", "th", "y",  // f0
    };
    return c >= 0xa0 && c <= 0xff ? L[c - 0xa0] : NULL;
}

// hiragana 0x3041..0x3096 in hepburn; katakana is the same table shifted by 0x60.
// "*" marks the small ya/yu/yo and tsu handled by the combining rules
static const char* const KANA[0x56] = {
    "a", "a", "i", "i", "u", "u", "e", "e", "o", "o",                          // ぁ..お
    "ka", "ga", "ki", "gi", "ku", "gu", "ke", "ge", "ko", "go",                // か..ご
    "sa", "za", "shi", "ji", "su", "zu", "se", "ze", "so", "zo",              // さ..ぞ
    "ta", "da", "chi", "ji", "*tsu", "tsu", "zu", "te", "de", "to", "do",     // た..ど
    "na", "ni", "nu", "ne", "no",                                              // な..の
    "ha", "ba", "pa", "hi", "bi", "pi", "fu", "bu", "pu", "he", "be", "pe", "ho", "bo", "po",
    "ma", "mi", "mu", "me", "mo",                                              // ま..も
    "*ya", "ya", "*yu", "yu", "*yo", "yo",                                     // ゃ..よ
    "ra", "ri", "ru", "re", "ro",                                              // ら..ろ
    "wa", "wa", "i", "e", "o", "n", "vu", "ka", "ke",                          // ゎ..ゖ
};

static bool is_small_vowel(u16 k) { return k <= 0x304a && (k & 1); }   // ぁぃぅぇぉ

// hangul syllables (korean consoles) in revised romanization: initial, vowel, final.
// a final before a silent initial carries over as the next syllable's sound (한아 -> hana)
static const char* const HG_L[19] = {"g", "kk", "n", "d", "tt", "r", "m", "b", "pp", "s", "ss", "", "j", "jj", "ch", "k", "t", "p", "h"};
static const char* const HG_V[21] = {"a", "ae", "ya", "yae", "eo", "e", "yeo", "ye", "o", "wa", "wae",
                                     "oe", "yo", "u", "wo", "we", "wi", "yu", "eu", "ui", "i"};
static const char* const HG_T[28] = {"", "k", "k", "k", "n", "n", "n", "t", "l", "k", "m", "l", "l", "l",
                                     "p", "l", "m", "p", "p", "t", "t", "ng", "t", "t", "k", "t", "p", "t"};
static const char* const HG_T_LINK[28] = {"", "g", "kk", "ks", "n", "nj", "n", "d", "r", "lg", "lm", "lb", "ls", "lt",
                                          "lp", "r", "m", "b", "bs", "s", "ss", "ng", "j", "ch", "k", "t", "p", ""};
#define HG_FIRST 0xac00
#define HG_LAST  0xd7a3

static int append(char* out, int n, int cap, const char* s) {
    while (*s && n < cap) out[n++] = *s++;
    return n;
}

// utf-16 mii name -> printable ascii for the latin-only font. latin-1 folds, kana becomes
// romaji, everything else is dropped; an empty result becomes "Mii <slot+1>"
static void convert_name(const u16* src, int slot, char* out, int cap) {
    char buf[48];
    int n = 0, kana_at = -1;
    bool sokuon = false, prev_l = false;
    for (int i = 0; i < 10 && src[i]; i++) {
        u16 c = src[i];
        if (c >= 0xff01 && c <= 0xff5e) c = (u16)(c - 0xfee0);    // full-width latin from japanese keyboards
        if (c == 0x3000) c = ' ';
        if (c >= 0x20 && c < 0x7f) { n = append(buf, n, 47, (char[]){(char)c, 0}); sokuon = false; continue; }
        const char* f = fold_latin(c);
        if (f) { n = append(buf, n, 47, f); sokuon = false; continue; }
        if (c >= HG_FIRST && c <= HG_LAST) {
            int sy = c - HG_FIRST, l = sy / 588, v = sy % 588 / 28, t = sy % 28;
            bool link = i + 1 < 10 && src[i + 1] >= HG_FIRST && src[i + 1] <= HG_LAST && (src[i + 1] - HG_FIRST) / 588 == 11;
            if (kana_at < 0) kana_at = n;
            n = append(buf, n, 47, l == 5 && prev_l ? "l" : HG_L[l]);   // ㄹㄹ is "ll"
            n = append(buf, n, 47, HG_V[v]);
            n = append(buf, n, 47, link ? HG_T_LINK[t] : HG_T[t]);
            prev_l = t == 8;
            continue;
        }
        prev_l = false;
        u16 k = c >= 0x30a1 && c <= 0x30f6 ? (u16)(c - 0x60) : c;
        if (k == 0x30fb) { n = append(buf, n, 47, " "); continue; }   // katakana middle dot
        if (k < 0x3041 || k > 0x3096) continue;                        // long vowel mark, kanji, symbols: dropped
        const char* r = KANA[k - 0x3041];
        if (kana_at < 0) kana_at = n;
        if (r[0] == '*' && r[1] == 't') { sokuon = true; continue; }
        if (r[0] == '*') {
            // small ya/yu/yo: kya, sha, cha, ja
            if (n > 0 && buf[n - 1] == 'i') {
                bool palatal = n >= 2 && (buf[n - 2] == 'h' || buf[n - 2] == 'j');
                n--;
                n = append(buf, n, 47, palatal ? r + 2 : r + 1);
            } else {
                n = append(buf, n, 47, r + 1);
            }
            continue;
        }
        if (is_small_vowel(k) && n > 1 && strchr("aiueo", buf[n - 1]) && !strchr("aiueo", buf[n - 2])) {
            buf[n - 1] = r[0];      // ティ -> ti, ファ -> fa
            continue;
        }
        if (sokuon && r[0] != 'n' && !strchr("aiueo", r[0])) n = append(buf, n, 47, r[0] == 'c' ? "t" : (char[]){r[0], 0});
        sokuon = false;
        n = append(buf, n, 47, r);
    }
    buf[n] = 0;
    if (kana_at >= 0 && buf[kana_at] >= 'a' && buf[kana_at] <= 'z' && kana_at == 0) buf[0] = (char)(buf[0] - 32);
    // trim, keep the first cap-1 characters
    int s = 0;
    while (buf[s] == ' ') s++;
    int len = (int)strlen(buf + s);
    if (len > cap - 1) len = cap - 1;
    while (len > 0 && buf[s + len - 1] == ' ') len--;
    if (len == 0) {
        snprintf(out, cap, "Mii %u", (unsigned)(u8)slot + 1u);
        return;
    }
    memcpy(out, buf + s, len);
    out[len] = 0;
}

// ------------------------------------------------------------------ records

bool mii_parse_record(const u8* r, int slot, MiiRecord* m) {
    memset(m, 0, sizeof *m);
    m->slot = (u8)slot;
    bool any = false;
    for (int i = 0; i < MII_RECORD_SIZE && !any; i++) any = r[i] != 0;
    if (!any) return false;
    int pos = 0;
    for (int i = 0; i < MF_COUNT; i++) {
        const FieldDef* fd = &FIELDS[i];
        if (fd->policy & MF_WIDE) {
            if (i == MF_MII_ID) m->mii_id = get_bits(r, pos, 32);
            else if (i == MF_SYSTEM_ID) m->system_id = get_bits(r, pos, 32);
            else {
                u16* dst = i == MF_NAME ? m->name16 : m->creator16;
                for (int k = 0; k < 10; k++) dst[k] = (u16)get_bits(r, pos + k * 16, 16);
            }
        } else {
            u32 v = get_bits(r, pos, fd->bits);
            if (v < fd->lo || v > fd->hi) {
                if (fd->policy & MF_REJECT) return false;
                if (fd->policy & MF_CLAMP) v = v < fd->lo ? fd->lo : fd->hi;
            }
            m->f[i] = (u8)v;
        }
        pos += fd->bits;
    }
    // a zero create id is how the system marks a free slot; bit 29 of the id is "delete me"
    if ((m->mii_id == 0 && m->system_id == 0) || (m->mii_id & 0x20000000u)) return false;
    convert_name(m->name16, slot, m->name, sizeof m->name);
    return true;
}

// ------------------------------------------------------------------ mapping onto peb parts

// mii part -> peb part, picked by eye from renders of every mii part. only parts that need
// no unlock are targets
// mii skins: light, golden tan, ruddy tan, peach, brown, dark brown
static const u8 SKIN_MAP[6] = {1, 3, 4, 2, 5, 7};
// mii hair colours: black, dark brown, auburn, ginger, grey, olive brown, light brown, blonde
static const u8 HAIR_COLOR_MAP[8] = {0, 1, 3, 4, 6, 2, 2, 5};
// the two mii hair styles that are headwear: 34 knit cap, 57 baseball cap
static const u8 HAT_MAP[72] = {[34] = 2, [57] = 1};
// peb hair: 0 bald 1 short 2 bob 3 ponytail 4 side part 5 long 6 bun 10 buzz 11 crew
// 12 tousled 13 long waves 15 afro 16 slicked 17 receding 18 short curls 19 shoulder
// 21 high top 22 bowl 23 pigtails
static const u8 HAIR_MAP[72] = {
    19, 12, 1, 13, 5, 2, 5, 13, 19, 16, 2, 12, 5, 2, 5, 13, 5, 2, 16, 23, 5, 2, 19, 4,
    13, 22, 4, 13, 23, 13, 0, 12, 22, 1, 1, 22, 11, 12, 12, 4, 12, 17, 13, 4, 2, 11, 6, 11,
    19, 21, 19, 4, 4, 18, 15, 4, 12, 1, 2, 16, 19, 3, 12, 2, 12, 10, 11, 16, 12, 22, 19, 19};
// peb eyes: 0 classic 1 dot 2 round 3 almond 4 hooded 5 lashes 8 narrow 10 downturned
// 11 upturned 12 large round 13 monolid 14 soft lashes 15 deep set
static const u8 EYE_MAP[48] = {
    5, 1, 0, 12, 5, 8, 3, 12, 4, 4, 12, 0, 0, 1, 8, 2, 4, 10, 1, 2, 14, 13, 11, 14,
    5, 10, 13, 3, 14, 5, 14, 4, 0, 2, 8, 5, 8, 11, 3, 2, 5, 15, 14, 15, 2, 14, 14, 8};
// peb brows: 0 arch 1 straight 2 soft 3 angled 4 bushy 5 thin arch 6 thick low 7 rounded
// 8 sharp 9 short thick 10 feathered 11 flat
static const u8 BROW_MAP[24] = {5, 0, 1, 5, 3, 8, 3, 2, 11, 0, 3, 9, 8, 2, 9, 10, 10, 7, 6, 5, 1, 8, 4, 2};
// peb mouths: 0 smile 1 open smile 2 smirk 3 neutral 4 grin 6 full lips 7 small smile
// 8 wide smile 9 smirk (other side) 10 thin line 11 pout
static const u8 MOUTH_MAP[24] = {6, 0, 11, 3, 11, 8, 1, 10, 3, 7, 3, 11, 3, 6, 4, 2, 1, 1, 3, 0, 9, 8, 4, 3};
// mii favourite colours: red orange yellow lime green blue sky pink purple brown white black
static const u8 OUTFIT_MAP[12] = {0, 1, 2, 3, 3, 5, 4, 6, 7, 1, 8, 12};
// peb faces: oval round long square
static const u8 FACE_MAP[8] = {0, 1, 2, 3, 0, 1, 2, 3};
// peb noses: 0 standard 1 button 2 narrow 3 wide 4 long 5 upturned 6 line 7 dots
static const u8 NOSE_MAP[12] = {1, 6, 7, 0, 3, 3, 4, 3, 4, 3, 5, 2};
// peb frames: 1 round 2 square 3 thin rect 4 browline 5 sunglasses
static const u8 GLASSES_MAP[9] = {0, 2, 3, 1, 4, 2, 5, 5, 5};
// mii eyes: black grey brown hazel blue green -> peb near black, grey, brown, hazel, blue, green
static const u8 EYE_COLOR_MAP[6] = {7, 5, 0, 2, 4, 3};
// [moustache][beard] -> peb facial hair: 1 moustache 2 full beard 4 goatee 5 chin strap
// 6 goatee + moustache shadow 7 short beard
static const u8 FACIAL_HAIR_MAP[4][4] = {{0, 4, 5, 2}, {1, 6, 7, 2}, {1, 6, 7, 2}, {1, 6, 7, 2}};

enum { MAP_TABLE, MAP_SCALE, MAP_ADJ };
typedef struct {
    u8 dst, kind, src;
    const u8* table;          // MAP_TABLE
    s8 centre, num, den;      // MAP_ADJ: (v - centre) * num / den, into PEB_ADJ_MIN..MAX
} PebMap;

#define MAP_T(field, src, t) {offsetof(Peb, field), MAP_TABLE, MF_##src, t, 0, 0, 1}
#define MAP_A(field, src, c, n, d) {offsetof(Peb, field), MAP_ADJ, MF_##src, NULL, c, n, d}
static const PebMap MAP[] = {
    MAP_T(skin, SKIN, SKIN_MAP), MAP_T(outfit, FAV_COLOR, OUTFIT_MAP), MAP_T(hair, HAIR_TYPE, HAIR_MAP),
    MAP_T(hat, HAIR_TYPE, HAT_MAP), MAP_T(hair_color, HAIR_COLOR, HAIR_COLOR_MAP), MAP_T(eyes, EYE_TYPE, EYE_MAP),
    MAP_T(brows, BROW_TYPE, BROW_MAP), MAP_T(mouth, LIP_TYPE, MOUTH_MAP),
    {offsetof(Peb, height), MAP_SCALE, MF_HEIGHT, NULL, 0, 0, 1},
    {offsetof(Peb, width), MAP_SCALE, MF_WEIGHT, NULL, 0, 0, 1},
    // placement: mii y grows downward, peb y upward; mii sizes step 0..8 around 4
    MAP_T(face, FACE_SHAPE, FACE_MAP), MAP_T(nose, NOSE_TYPE, NOSE_MAP), MAP_T(glasses, GLASSES_TYPE, GLASSES_MAP),
    MAP_T(eye_color, EYE_COLOR, EYE_COLOR_MAP),
    MAP_A(eye_size, EYE_SIZE, 4, 2, 1), MAP_A(eye_y, EYE_Y, 12, -2, 3), MAP_A(eye_gap, EYE_X, 2, 4, 5),
    MAP_A(brow_size, BROW_SIZE, 4, 2, 1), MAP_A(brow_y, BROW_Y, 10, -1, 1), MAP_A(brow_gap, BROW_X, 2, 4, 5),
    MAP_A(nose_size, NOSE_SIZE, 4, 2, 1), MAP_A(nose_y, NOSE_Y, 9, -8, 9),
    MAP_A(mouth_size, LIP_SIZE, 4, 2, 1), MAP_A(mouth_y, LIP_Y, 13, -8, 13),
};
#undef MAP_T
#undef MAP_A

void mii_to_peb(const MiiRecord* m, Peb* p) {
    peb_default(p);
    snprintf(p->name, sizeof p->name, "%s", m->name);
    u8* base = (u8*)p;
    for (int i = 0; i < (int)(sizeof MAP / sizeof MAP[0]); i++) {
        const PebMap* r = &MAP[i];
        int v = m->f[r->src];
        switch (r->kind) {
            case MAP_TABLE: base[r->dst] = r->table[v]; break;
            case MAP_SCALE: base[r->dst] = (u8)(v * 2 + (v >> 6)); break;     // 0..127 -> 0..255, 64 -> 128
            case MAP_ADJ: *(s8*)(base + r->dst) = (s8)clampi((v - r->centre) * r->num / r->den, PEB_ADJ_MIN, PEB_ADJ_MAX); break;
            default: break;
        }
    }
    // clothing cut has no mii counterpart: a stable pick from the mii's id
    p->body = (u8)((m->mii_id ^ (m->mii_id >> 9)) % PEB_BODIES);
    p->extra = 0;
    switch (m->f[MF_FACIAL_FEATURE]) {
        case 1: case 2: case 9: p->extra |= PEB_EXTRA_BLUSH; break;
        case 3: p->extra |= PEB_EXTRA_FRECKLES; break;
        case 4: case 5: case 6: case 7: case 8: case 10: case 11: p->extra |= PEB_EXTRA_LINES; break;
        default: break;
    }
    p->facial_hair = FACIAL_HAIR_MAP[m->f[MF_MUSTACHE] & 3][m->f[MF_BEARD] & 3];
    p->flags = (u8)((m->f[MF_HAIR_PART] ? PEB_FLAG_HAIR_FLIP : 0) | (m->f[MF_MOLE] ? PEB_FLAG_MOLE : 0));
}

// ------------------------------------------------------------------ database

MiiDbStatus mii_check_db(const u8* d, int len) {
    if (len != MII_DB_SIZE) return MII_DB_BAD_SIZE;
    if (memcmp(d, "RNOD", 4)) return MII_DB_BAD_MAGIC;
    u16 stored = (u16)(d[MII_DB_SIZE - 2] << 8 | d[MII_DB_SIZE - 1]);
    return mii_crc16(d, MII_DB_SIZE - 2) == stored ? MII_DB_OK : MII_DB_BAD_CRC;
}

int mii_parse_db(const u8* d, int len, MiiRecord* out, int max) {
    if (mii_check_db(d, len) != MII_DB_OK) return 0;
    int n = 0;
    for (int i = 0; i < MII_DB_SLOTS && n < max; i++)
        if (mii_parse_record(d + 4 + i * MII_RECORD_SIZE, i, &out[n])) n++;
    return n;
}

static MiiDbStatus s_status = MII_DB_MISSING;
MiiDbStatus mii_last_status(void) { return s_status; }

// one extra block shows a file longer than the database instead of silently cutting it
#define READ_BYTES ((MII_DB_SIZE + 32 + 31) & ~31)

int mii_read_wii(MiiRecord* out, int max, MiiDbStatus* status) {
    MiiDbStatus st = MII_DB_UNREADABLE;
    int n = 0;
    s32 fd = -1;
    u8* buf = NULL;
    if (ISFS_Initialize() < 0) goto done;
    fd = ISFS_Open(MII_DB_PATH, ISFS_OPEN_READ);
    if (fd < 0) {
        // -106 no such file; -102 the running ios refuses this app the file (see docs/COMPATIBILITY.md)
        st = fd == -106 ? MII_DB_MISSING : fd == -102 ? MII_DB_DENIED : MII_DB_UNREADABLE;
        goto done;
    }
    buf = pi_alloc(READ_BYTES, 32, "mii db");
    s32 got = ISFS_Read(fd, buf, READ_BYTES);
    ISFS_Close(fd);
    if (got < 0) goto done;
    st = mii_check_db(buf, got);
    if (st == MII_DB_OK) n = mii_parse_db(buf, got, out, max);
done:
    if (buf) pi_free(buf);
    s_status = st;
    if (status) *status = st;
    test_log("mii: %s, %d miis (isfs fd %d)", mii_status_name(st), n, (int)fd);
    return n;
}

// a player-exported database dropped on the sd card or usb drive: the supported path on every
// console, and the only one on a wii mini (no sd slot, usb only). storage_read handles sd:/usb:
int mii_read_card(MiiRecord* out, int max, MiiDbStatus* status) {
    MiiDbStatus st = MII_DB_MISSING;
    int n = 0;
    u8* buf = pi_alloc(READ_BYTES, 32, "mii db card");
    int got = storage_read("RFL_DB.dat", buf, READ_BYTES);
    if (got > 0) {
        st = mii_check_db(buf, got);
        if (st == MII_DB_OK) n = mii_parse_db(buf, got, out, max);
    }
    pi_free(buf);
    if (status) *status = st;
    test_log("mii: card %s, %d miis (%d bytes)", mii_status_name(st), n, got);
    return n;
}

// imports the owner's miis: a database the player placed on the card takes priority, then the
// console's own copy. either way every record is validated before it becomes a peb
int mii_import_from_wii(Peb* out, int max) {
    if (max > MII_DB_SLOTS) max = MII_DB_SLOTS;
    if (max <= 0) return 0;
    MiiRecord* rec = pi_alloc(sizeof(MiiRecord) * max, 32, "mii records");
    MiiDbStatus card_st = MII_DB_MISSING;
    int n = mii_read_card(rec, max, &card_st);
    if (n == 0) {
        MiiDbStatus wii_st;
        n = mii_read_wii(rec, max, &wii_st);
        // report the card status only when there was no console copy to fall back to either
        s_status = (n == 0 && card_st != MII_DB_MISSING) ? card_st : wii_st;
    } else {
        s_status = card_st;
    }
    for (int i = 0; i < n; i++) mii_to_peb(&rec[i], &out[i]);
    pi_free(rec);
    return n;
}

// ------------------------------------------------------------------ self test

// independent writer: places a field by absolute bit position, msb first
static void put_bits(u8* rec, int pos, int n, u32 v) {
    for (int i = 0; i < n; i++, pos++) {
        u8 mask = (u8)(0x80 >> (pos & 7));
        if ((v >> (n - 1 - i)) & 1) rec[pos >> 3] |= mask;
        else rec[pos >> 3] &= (u8)~mask;
    }
}

static int field_pos(int id) {
    int pos = 0;
    for (int i = 0; i < id; i++) pos += FIELDS[i].bits;
    return pos;
}

static void put_field(u8* r, int id, u32 v) { put_bits(r, field_pos(id), FIELDS[id].bits, v); }

static void put_name(u8* r, int id, const u16* s) {
    for (int i = 0; i < 10; i++) put_bits(r, field_pos(id) + i * 16, 16, s[i]);
}

static void make_default(u8* r, u32 id) {
    memset(r, 0, MII_RECORD_SIZE);
    // the mii channel's fresh male mii, as found in a real console's record
    static const struct { u8 f, v; } D[] = {
        {MF_HEIGHT, 64}, {MF_WEIGHT, 64}, {MF_HAIR_TYPE, 33}, {MF_HAIR_COLOR, 1}, {MF_BROW_TYPE, 6},
        {MF_BROW_ROT, 6}, {MF_BROW_COLOR, 1}, {MF_BROW_SIZE, 4}, {MF_BROW_Y, 10}, {MF_BROW_X, 2},
        {MF_EYE_TYPE, 2}, {MF_EYE_ROT, 4}, {MF_EYE_Y, 12}, {MF_EYE_SIZE, 4}, {MF_EYE_X, 2},
        {MF_NOSE_TYPE, 1}, {MF_NOSE_SIZE, 4}, {MF_NOSE_Y, 9}, {MF_LIP_TYPE, 23}, {MF_LIP_SIZE, 4},
        {MF_LIP_Y, 13}, {MF_GLASSES_SIZE, 4}, {MF_GLASSES_Y, 10}, {MF_MUSTACHE_SIZE, 4},
        {MF_MUSTACHE_Y, 10}, {MF_MOLE_SIZE, 4}, {MF_MOLE_Y, 20}, {MF_MOLE_X, 2}};
    for (int i = 0; i < (int)(sizeof D / sizeof D[0]); i++) put_field(r, D[i].f, D[i].v);
    put_field(r, MF_MII_ID, id);
    put_field(r, MF_SYSTEM_ID, 0x5e1a1e00u);
}

static bool name_is(const u16* src, const char* want) {
    MiiRecord m;
    u8 r[MII_RECORD_SIZE];
    make_default(r, 0x80000001u);
    put_name(r, MF_NAME, src);
    if (!mii_parse_record(r, 6, &m)) return false;
    if (strcmp(m.name, want)) test_log("mii: name came out as '%s', want '%s'", m.name, want);
    return !strcmp(m.name, want);
}

static bool peb_parts_free(const Peb* p) {
    return progress_unlock_cost(UNLOCK_HAT, p->hat) == 0 && progress_unlock_cost(UNLOCK_HAIR, p->hair) == 0 &&
           progress_unlock_cost(UNLOCK_OUTFIT, p->outfit) == 0 && progress_unlock_cost(UNLOCK_EYES, p->eyes) == 0 &&
           progress_unlock_cost(UNLOCK_MOUTH, p->mouth) == 0;
}

void mii_selftest(void) {
    test_expect(mii_crc16((const u8*)"123456789", 9) == 0x31c3, "mii: crc-16/xmodem check value");
    u8 r[MII_RECORD_SIZE];
    MiiRecord m;
    make_default(r, 0x89d5008au);
    test_expect(field_pos(MF_NAME) == 0x02 * 8 && field_pos(MF_HEIGHT) == 0x16 * 8 && field_pos(MF_MII_ID) == 0x18 * 8 &&
                    field_pos(MF_FACE_SHAPE) == 0x20 * 8 && field_pos(MF_HAIR_TYPE) == 0x22 * 8 &&
                    field_pos(MF_BROW_TYPE) == 0x24 * 8 && field_pos(MF_EYE_TYPE) == 0x28 * 8 &&
                    field_pos(MF_NOSE_TYPE) == 0x2c * 8 && field_pos(MF_LIP_TYPE) == 0x2e * 8 &&
                    field_pos(MF_GLASSES_TYPE) == 0x30 * 8 && field_pos(MF_MUSTACHE) == 0x32 * 8 &&
                    field_pos(MF_MOLE) == 0x34 * 8 && field_pos(MF_CREATOR) == 0x36 * 8,
                "mii: field offsets match wiibrew");
    test_expect(mii_parse_record(r, 0, &m) && m.mii_id == 0x89d5008au && m.f[MF_HAIR_TYPE] == 33 && m.f[MF_BROW_Y] == 10 &&
                    !strcmp(m.name, "Mii 1"),
                "mii: default record parses, nameless becomes 'Mii 1' (%s)", m.name);
    // every field at its max, then one past it: reject fields hide the mii, clamp fields clamp
    for (int i = 0; i < MF_COUNT; i++) {
        if (FIELDS[i].policy & MF_WIDE) continue;
        u32 all = (1u << FIELDS[i].bits) - 1;
        make_default(r, 0x80000002u);
        put_field(r, i, FIELDS[i].hi);
        bool ok = mii_parse_record(r, 1, &m);
        test_expect(i == MF_INVALID || (ok && m.f[i] == FIELDS[i].hi), "mii: %s at max %d parses", FIELDS[i].name, FIELDS[i].hi);
        if (FIELDS[i].hi == all) continue;
        put_field(r, i, all);
        ok = mii_parse_record(r, 1, &m);
        if (FIELDS[i].policy & MF_REJECT) test_expect(!ok, "mii: %s=%u hides the mii", FIELDS[i].name, (unsigned)all);
        else test_expect(ok && m.f[i] == FIELDS[i].hi, "mii: %s=%u clamps to %d (%d)", FIELDS[i].name, (unsigned)all, FIELDS[i].hi, m.f[i]);
    }
    make_default(r, 0x80000003u);
    put_field(r, MF_BROW_Y, 0);
    test_expect(mii_parse_record(r, 1, &m) && m.f[MF_BROW_Y] == 3, "mii: brow_y below 3 clamps up");
    make_default(r, 0xa0000003u);
    test_expect(!mii_parse_record(r, 1, &m), "mii: delete-flagged id is skipped");
    make_default(r, 0);
    put_field(r, MF_SYSTEM_ID, 0);
    test_expect(!mii_parse_record(r, 1, &m), "mii: zero create id is a free slot");

    // names: accents, kana in both scripts, full-width latin, kanji fallback, length
    static const u16 zoe[10] = {'Z', 'o', 0xeb};
    static const u16 sakura[10] = {0x3055, 0x304f, 0x3089};                 // さくら
    static const u16 kenta[10] = {0x30b1, 0x30f3, 0x30bf};                  // ケンタ
    static const u16 shoko[10] = {0x3057, 0x3087, 0x3046, 0x3053};          // しょうこ
    static const u16 matcha[10] = {0x30de, 0x30c3, 0x30c1, 0x30e3};         // マッチャ
    static const u16 yamada[10] = {0x5c71, 0x7530};                         // 山田
    static const u16 wide[10] = {0xff21, 0xff4b, 0xff49};                   // Ａｋｉ
    static const u16 ten[10] = {'M', 'a', 'x', 'i', 'm', 'i', 'l', 'i', 'a', 'n'};
    static const u16 ctrl[10] = {1, 'B', 0x0a, 'o', 0xd800, 'b', 0xffff};
    static const u16 minjun[10] = {0xbbfc, 0xc900};                         // 민준
    static const u16 seoyeon[10] = {0xc11c, 0xc5f0};                        // 서연
    static const u16 hana[10] = {0xd55c, 0xc544};                           // 한아
    static const u16 seolli[10] = {0xc124, 0xb9ac};                         // 설리
    test_expect(name_is(zoe, "Zoe"), "mii: latin-1 folds");
    test_expect(name_is(sakura, "Sakura") && name_is(kenta, "Kenta") && name_is(shoko, "Shouko") && name_is(matcha, "Matcha"),
                "mii: kana to romaji");
    test_expect(name_is(yamada, "Mii 7") && name_is(wide, "Aki") && name_is(ten, "Maximilian") && name_is(ctrl, "Bob"),
                "mii: kanji fallback, full-width, 10 chars, control chars");
    test_expect(name_is(minjun, "Minjun") && name_is(seoyeon, "Seoyeon") && name_is(hana, "Hana") && name_is(seolli, "Seolli"),
                "mii: hangul to revised romanization");

    // mapping: the owner's mii keeps his look, and every mii part lands on a free peb part
    make_default(r, 0x89d5008au);
    static const struct { u8 f, v; } SUNNY[] = {
        {MF_FAV_COLOR, 11}, {MF_SKIN, 1}, {MF_HAIR_TYPE, 64}, {MF_HAIR_COLOR, 0}, {MF_BROW_TYPE, 18},
        {MF_BROW_COLOR, 0}, {MF_EYE_TYPE, 31}, {MF_EYE_COLOR, 2}, {MF_NOSE_TYPE, 6}, {MF_LIP_TYPE, 0},
        {MF_LIP_COLOR, 2}, {MF_MUSTACHE, 2}, {MF_MUSTACHE_SIZE, 3}, {MF_BEARD, 1}};
    for (int i = 0; i < (int)(sizeof SUNNY / sizeof SUNNY[0]); i++) put_field(r, SUNNY[i].f, SUNNY[i].v);
    Peb p;
    mii_parse_record(r, 0, &m);
    mii_to_peb(&m, &p);
    test_expect(p.outfit == 12 && p.skin == 3 && p.hair == 12 && p.eyes == 4 && p.brows == 6 && p.mouth == 6 &&
                    p.hair_color == 0 && p.face == 0 && p.nose == 4 && p.facial_hair == 6 && p.eye_color == 0,
                "mii: owner maps to black, tan, tousled, hooded, thick low brows, full lips, goatee + shadow "
                "(%d %d %d %d %d %d %d)", p.outfit, p.skin, p.hair, p.eyes, p.brows, p.mouth, p.facial_hair);
    int bad = 0;
    for (int f = 0; f < 5; f++) {
        static const u8 FID[5] = {MF_HAIR_TYPE, MF_EYE_TYPE, MF_BROW_TYPE, MF_LIP_TYPE, MF_FAV_COLOR};
        for (int v = 0; v <= FIELDS[FID[f]].hi; v++) {
            make_default(r, 0x80000004u);
            put_field(r, FID[f], v);
            if (!mii_parse_record(r, 2, &m)) { bad++; continue; }
            mii_to_peb(&m, &p);
            if (!peb_parts_free(&p) || p.hair >= PEB_HAIRS || p.eyes >= PEB_EYES || p.brows >= PEB_BROWS ||
                p.mouth >= PEB_MOUTHS || p.outfit >= PEB_OUTFITS || p.hat >= PEB_HATS)
                bad++;
        }
    }
    test_expect(bad == 0, "mii: every part maps onto a free peb part (%d bad)", bad);

    // database: built in memory, checked by size, magic and crc
    u8* db = pi_alloc(MII_DB_SIZE, 32, "mii selftest db");
    MiiRecord* out = pi_alloc(sizeof(MiiRecord) * MII_DB_SLOTS, 32, "mii selftest records");
    memcpy(db, "RNOD", 4);
    memcpy(db + 0x1d00, "RNHD", 4);
    make_default(db + 4, 0x80000010u);
    make_default(db + 4 + 99 * MII_RECORD_SIZE, 0x80000011u);
    u16 crc = mii_crc16(db, MII_DB_SIZE - 2);
    db[MII_DB_SIZE - 2] = (u8)(crc >> 8);
    db[MII_DB_SIZE - 1] = (u8)crc;
    int n = mii_parse_db(db, MII_DB_SIZE, out, MII_DB_SLOTS);
    test_expect(n == 2 && out[0].slot == 0 && out[1].slot == 99, "mii: first and last slot read (%d)", n);
    test_expect(mii_check_db(db, MII_DB_SIZE - 1) == MII_DB_BAD_SIZE && mii_check_db(db, 4) == MII_DB_BAD_SIZE,
                "mii: short database rejected");
    db[700] ^= 4;
    test_expect(mii_check_db(db, MII_DB_SIZE) == MII_DB_BAD_CRC && mii_parse_db(db, MII_DB_SIZE, out, MII_DB_SLOTS) == 0,
                "mii: one flipped bit fails the crc");
    db[700] ^= 4;
    db[0] = 'X';
    test_expect(mii_check_db(db, MII_DB_SIZE) == MII_DB_BAD_MAGIC, "mii: wrong magic rejected");
    pi_free(out);
    pi_free(db);

    // random records: whatever is accepted must stay in range and map onto valid parts
    Rng rng = {0x5eed};
    int accepted = 0;
    bad = 0;
    for (int t = 0; t < 4000; t++) {
        for (int i = 0; i < MII_RECORD_SIZE; i++) r[i] = (u8)rng_u32(&rng);
        if (!mii_parse_record(r, t % MII_DB_SLOTS, &m)) continue;
        accepted++;
        for (int i = 0; i < MF_COUNT; i++)
            if (!(FIELDS[i].policy & MF_WIDE) && (m.f[i] < FIELDS[i].lo || m.f[i] > FIELDS[i].hi)) bad++;
        mii_to_peb(&m, &p);
        if (!peb_parts_free(&p) || p.skin >= PEB_SKINS || p.hair_color >= PEB_HAIR_COLORS || p.body >= PEB_BODIES ||
            p.name[0] == 0 || p.name[10] != 0)
            bad++;
        for (int i = 0; p.name[i]; i++) bad += (u8)p.name[i] < 0x20 || (u8)p.name[i] > 0x7e;
    }
    test_expect(bad == 0, "mii: %d random records accepted, %d out of range", accepted, bad);
    test_log("mii selftest done: %d random records accepted of 4000", accepted);
}
