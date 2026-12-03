// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// mii import. record layout (0x4A bytes, big-endian, fields packed msb first), per
// wiibrew "Mii data" and cross-checked against mii2studio's gen1_wii.ksy:
//   0x00 u16  invalid:1 female:1 month:4 day:5 fav_color:4 favorite:1
//   0x02 u16[10] name (utf-16be)
//   0x16 u8 height (0..127), 0x17 u8 weight (0..127)
//   0x18 u32 mii id, 0x1c u32 system id
//   0x20 u16  face_shape:3 skin:3 facial_feature:4 unk:3 mingle_off:1 unk:1 downloaded:1
//   0x22 u16  hair_type:7 hair_color:3 hair_part:1 unk:5
//   0x24 u32  brow_type:5 unk:1 rot:4 unk:6 color:3 size:4 vert:5 horiz:4
//   0x28 u32  eye_type:6 unk:2 rot:3 vert:5 color:3 unk:1 size:3 horiz:4 unk:5
//   0x2c u16  nose; 0x2e u16 lip_type:5 color:2 size:4 vert:5
//   0x30 u16  glasses_type:4 color:3 unk:1 size:3 vert:5
//   0x32 u16  mustache:2 beard:2 color:3 size:4 vert:5
//   0x36 u16[10] creator name
// RFL_DB.dat starts with "RNOD" followed by 100 records.
#include "mii_import.h"
#include "pebs_internal.h"
#include "test.h"

#include <stdio.h>

static u16 be16(const u8* p) { return (u16)(p[0] << 8 | p[1]); }
static u32 be32(const u8* p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

// common latin-1 letters folded to ascii so names like "Zoé" survive
static char fold(u16 c) {
    if (c >= 0x20 && c < 0x7f) return (char)c;
    switch (c) {
        case 0xe7: return 'c'; case 0xc7: return 'C';
        case 0xf1: return 'n'; case 0xd1: return 'N';
        case 0xdf: return 's';
        default: break;
    }
    if (c >= 0xe0 && c <= 0xe5) return 'a';
    if (c >= 0xc0 && c <= 0xc5) return 'A';
    if (c >= 0xe8 && c <= 0xeb) return 'e';
    if (c >= 0xc8 && c <= 0xcb) return 'E';
    if (c >= 0xec && c <= 0xef) return 'i';
    if (c >= 0xcc && c <= 0xcf) return 'I';
    if ((c >= 0xf2 && c <= 0xf6) || c == 0xf8) return 'o';
    if ((c >= 0xd2 && c <= 0xd6) || c == 0xd8) return 'O';
    if (c >= 0xf9 && c <= 0xfc) return 'u';
    if (c >= 0xd9 && c <= 0xdc) return 'U';
    if (c == 0xfd || c == 0xff) return 'y';
    return 0;
}

bool mii_parse_record(const u8* r, MiiRecord* m) {
    memset(m, 0, sizeof *m);
    bool any = false;
    for (int i = 0; i < MII_RECORD_SIZE; i++) any |= r[i] != 0;
    if (!any) return false;
    u16 a = be16(r);
    if (a & 0x8000) return false;
    m->female = (a >> 14) & 1;
    m->fav_color = (a >> 1) & 0xf;
    int n = 0;
    for (int i = 0; i < 10 && n < 10; i++) {
        u16 c = be16(r + 2 + i * 2);
        if (!c) break;
        char k = fold(c);
        if (k) m->name[n++] = k;
    }
    m->name[n] = 0;
    m->height = r[0x16] & 0x7f;
    m->weight = r[0x17] & 0x7f;
    m->mii_id = be32(r + 0x18);
    u16 f = be16(r + 0x20);
    m->face_shape = f >> 13;
    m->skin = (f >> 10) & 7;
    m->facial_feature = (f >> 6) & 0xf;
    u16 h = be16(r + 0x22);
    m->hair_type = h >> 9;
    m->hair_color = (h >> 6) & 7;
    m->hair_part = (h >> 5) & 1;
    m->brow_type = be32(r + 0x24) >> 27;
    m->eye_type = be32(r + 0x28) >> 26;
    m->mouth_type = be16(r + 0x2e) >> 11;
    m->glasses_type = be16(r + 0x30) >> 12;
    u16 fh = be16(r + 0x32);
    m->mustache = fh >> 14;
    m->beard = (fh >> 12) & 3;
    // out-of-range parts mean a corrupt or foreign slot
    if (m->mii_id == 0 || m->hair_type > 71 || m->eye_type > 47 || m->brow_type > 23 || m->mouth_type > 23 ||
        m->skin > 5 || m->fav_color > 11)
        return false;
    m->valid = true;
    return true;
}

// ------------------------------------------------------------------ mapping onto peb parts

static int nearest(GXColor c, const GXColor* pal, int n) {
    int best = 0, bd = 1 << 30;
    for (int i = 0; i < n; i++) {
        int dr = c.r - pal[i].r, dg = c.g - pal[i].g, db = c.b - pal[i].b;
        int d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

// hair types that come with back hair in the mii renderer's tile set: the long styles
static bool has_back_hair(int t) {
    static const u8 longs[] = {12, 18, 19, 21, 22, 26, 36, 37, 40, 41, 65, 66, 67, 68, 69, 70};
    if (t >= 43 && t <= 62) return true;
    for (int i = 0; i < (int)sizeof longs; i++) if (longs[i] == t) return true;
    return false;
}

extern const GXColor PEB_SKIN[PEB_SKINS];
extern const GXColor PEB_HAIR_RGB[PEB_HAIR_COLORS];

void mii_to_peb(const MiiRecord* m, Peb* p) {
    peb_default(p);
    snprintf(p->name, sizeof p->name, "%s", m->name[0] ? m->name : "Mii");
    // mii favorite colors: red orange yellow lime forest royal sky pink purple brown white black
    static const u8 OUT[12] = {0, 1, 2, 3, 3, 5, 4, 6, 7, 1, 8, 9};
    p->outfit = OUT[m->fav_color % 12];
    static const u32 SKIN[6] = {0xECCFBD, 0xF7BC7D, 0xD78A48, 0xF5B189, 0x995122, 0x563010};
    p->skin = nearest(hexc(SKIN[m->skin % 6]), PEB_SKIN, PEB_SKINS);
    static const u32 HAIRC[8] = {0x111111, 0x332222, 0x441111, 0xBB6644, 0x8888AA, 0x443322, 0x996644, 0xDDBB99};
    p->hair_color = nearest(hexc(HAIRC[m->hair_color & 7]), PEB_HAIR_RGB, 8);   // natural colors only
    p->height = (u8)(m->height * 2 + (m->height >> 6));
    p->width = (u8)(m->weight * 2 + (m->weight >> 6));
    // hair: long styles keep their length, short ones stay short (imports only use free parts)
    if (has_back_hair(m->hair_type)) {
        static const u8 L[4] = {2, 5, 3, 6};
        p->hair = L[m->hair_type % 4];
    } else {
        p->hair = m->hair_part ? 4 : (m->hair_type % 3 == 0 ? 4 : 1);
    }
    p->eyes = (u8)((m->eye_type * 5 + 1) % 6);
    if (m->female && p->eyes == 0) p->eyes = 5;
    p->brows = m->brow_type % PEB_BROWS;
    p->mouth = m->mouth_type % 5;
    p->body = (u8)((m->mii_id ^ (m->mii_id >> 9)) % PEB_BODIES);
    p->hat = 0;
    p->extra = 0;
    if (m->glasses_type) p->extra |= PEB_EXTRA_GLASSES;
    if (m->mustache) p->extra |= PEB_EXTRA_MUSTACHE;
    if (m->beard) p->extra |= PEB_EXTRA_BEARD | PEB_EXTRA_MUSTACHE;
    switch (m->facial_feature) {
        case 1: case 2: case 3: case 9: p->extra |= PEB_EXTRA_BLUSH; break;
        case 4: case 5: case 6: case 7: case 8: case 10: case 11: p->extra |= PEB_EXTRA_LINES; break;
        default: break;
    }
}

int mii_parse_db(const u8* data, int len, Peb* out, int max) {
    if (len < 4 + MII_RECORD_SIZE || memcmp(data, "RNOD", 4)) return 0;
    int n = 0, slots = (len - 4) / MII_RECORD_SIZE;
    if (slots > MII_DB_MAX) slots = MII_DB_MAX;
    for (int i = 0; i < slots && n < max; i++) {
        MiiRecord m;
        if (mii_parse_record(data + 4 + i * MII_RECORD_SIZE, &m)) mii_to_peb(&m, &out[n++]);
    }
    return n;
}

// ------------------------------------------------------------------ nand

#define DB_BYTES ((4 + MII_DB_MAX * MII_RECORD_SIZE + 31) & ~31)

int mii_import_from_wii(Peb* out, int max) {
    static bool isfs_up;
    if (!isfs_up) {
        if (ISFS_Initialize() < 0) { test_log("mii: isfs unavailable"); return 0; }
        isfs_up = true;
    }
    u8* buf = pebs_alloc(DB_BYTES, 32);
    if (!buf) return 0;
    s32 fd = ISFS_Open("/shared2/menu/FaceLib/RFL_DB.dat", ISFS_OPEN_READ);
    if (fd < 0) {
        static bool said;
        if (!said) test_log("mii: no mii database on this console (%d)", (int)fd);
        said = true;
        pebs_free(buf, DB_BYTES);
        return 0;
    }
    s32 got = ISFS_Read(fd, buf, DB_BYTES);
    ISFS_Close(fd);
    int n = got > 0 ? mii_parse_db(buf, got, out, max) : 0;
    test_log("mii: read %d bytes, %d miis", (int)got, n);
    pebs_free(buf, DB_BYTES);
    return n;
}

// ------------------------------------------------------------------ self test

// independent writer: places a field by absolute bit position in the record, msb first
static void put_bits(u8* rec, int bitpos, int nbits, u32 v) {
    for (int i = 0; i < nbits; i++) {
        int bit = (v >> (nbits - 1 - i)) & 1;
        int at = bitpos + i;
        if (bit) rec[at >> 3] |= (u8)(0x80 >> (at & 7));
        else rec[at >> 3] &= (u8)~(0x80 >> (at & 7));
    }
}

static void make_record(u8* r, const char* name16, int n16, bool female, int fav, int height, int weight, u32 id,
                        int skin, int feature, int hair, int haircol, int part, int brow, int eye, int lip, int glasses,
                        int mustache, int beard) {
    memset(r, 0, MII_RECORD_SIZE);
    put_bits(r, 0, 1, 0);
    put_bits(r, 1, 1, female);
    put_bits(r, 2, 4, 7);           // birth month
    put_bits(r, 6, 5, 21);          // birth day
    put_bits(r, 11, 4, fav);
    put_bits(r, 15, 1, 1);
    for (int i = 0; i < n16; i++) put_bits(r, (0x02 + i * 2) * 8, 16, (u8)name16[i]);
    put_bits(r, 0x16 * 8, 8, height);
    put_bits(r, 0x17 * 8, 8, weight);
    put_bits(r, 0x18 * 8, 32, id);
    put_bits(r, 0x1c * 8, 32, 0x12345678);
    put_bits(r, 0x20 * 8, 3, 2);           // face shape
    put_bits(r, 0x20 * 8 + 3, 3, skin);
    put_bits(r, 0x20 * 8 + 6, 4, feature);
    put_bits(r, 0x22 * 8, 7, hair);
    put_bits(r, 0x22 * 8 + 7, 3, haircol);
    put_bits(r, 0x22 * 8 + 10, 1, part);
    put_bits(r, 0x24 * 8, 5, brow);
    put_bits(r, 0x24 * 8 + 16, 3, haircol);   // brow color
    put_bits(r, 0x28 * 8, 6, eye);
    put_bits(r, 0x2e * 8, 5, lip);
    put_bits(r, 0x30 * 8, 4, glasses);
    put_bits(r, 0x32 * 8, 2, mustache);
    put_bits(r, 0x32 * 8 + 2, 2, beard);
}

void mii_selftest(void) {
    static u8 db[4 + 4 * MII_RECORD_SIZE];
    memcpy(db, "RNOD", 4);
    // slot 0: a full record with an accented name
    static const char nm[] = {'A', 'n', 'a', ' ', 'L', (char)0xfa, 'c', 'i', 'a'};
    u8* r0 = db + 4;
    make_record(r0, nm, 9, true, 6, 100, 30, 0x8a1b2c3du, 4, 9, 44, 7, 0, 7, 13, 22, 2, 1, 0);
    MiiRecord m;
    bool ok = mii_parse_record(r0, &m);
    test_expect(ok, "mii: synthetic record parses");
    test_expect(!strcmp(m.name, "Ana Lucia"), "mii: name '%s'", m.name);
    test_expect(m.female && m.fav_color == 6 && m.height == 100 && m.weight == 30,
                "mii: header fields f=%d fav=%d h=%d w=%d", m.female, m.fav_color, m.height, m.weight);
    test_expect(m.skin == 4 && m.facial_feature == 9 && m.hair_type == 44 && m.hair_color == 7,
                "mii: face/hair skin=%d feat=%d hair=%d col=%d", m.skin, m.facial_feature, m.hair_type, m.hair_color);
    test_expect(m.brow_type == 7 && m.eye_type == 13 && m.mouth_type == 22 && m.glasses_type == 2 && m.mustache == 1 && m.beard == 0,
                "mii: parts brow=%d eye=%d mouth=%d glasses=%d mus=%d beard=%d", m.brow_type, m.eye_type, m.mouth_type,
                m.glasses_type, m.mustache, m.beard);
    Peb p;
    mii_to_peb(&m, &p);
    test_expect(p.outfit == 4 && p.height == 201 && p.width == 60, "mii: mapped outfit=%d h=%d w=%d", p.outfit, p.height, p.width);
    test_expect(p.hair == 2 || p.hair == 3 || p.hair == 5 || p.hair == 6, "mii: long hair maps to a long style (%d)", p.hair);
    test_expect(p.hair_color == 5, "mii: blonde maps to blonde (%d)", p.hair_color);
    test_expect((p.extra & PEB_EXTRA_GLASSES) && (p.extra & PEB_EXTRA_MUSTACHE) && (p.extra & PEB_EXTRA_BLUSH),
                "mii: extras %d", p.extra);
    test_expect(p.eyes < 6 && p.mouth < 5 && p.hair < 7 && p.outfit < 10, "mii: imports stay on free parts");
    // slot 1 empty, slot 2 flagged invalid, slot 3 a short-haired man
    u8* r2 = db + 4 + 2 * MII_RECORD_SIZE;
    make_record(r2, "Bob", 3, false, 0, 64, 64, 0x11111111u, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0);
    put_bits(r2, 0, 1, 1);
    u8* r3 = db + 4 + 3 * MII_RECORD_SIZE;
    make_record(r3, "Kenji", 5, false, 11, 127, 0, 0x22222222u, 1, 0, 3, 0, 1, 4, 2, 3, 0, 0, 2);
    Peb out[4];
    int n = mii_parse_db(db, sizeof db, out, 4);
    test_expect(n == 2, "mii: db with 1 empty + 1 invalid slot gives 2 pebs (%d)", n);
    test_expect(n == 2 && !strcmp(out[1].name, "Kenji") && out[1].outfit == 9 && out[1].hair == 4 &&
                    (out[1].extra & PEB_EXTRA_BEARD),
                "mii: second peb %s outfit=%d hair=%d extra=%d", out[1].name, out[1].outfit, out[1].hair, out[1].extra);
    test_expect(mii_parse_db((const u8*)"XXXX", 4, out, 4) == 0, "mii: rejects a non-RNOD file");
    // malformed input: random bytes, all-ones, truncated databases. nothing may crash and
    // every accepted record must map onto valid peb parts
    Rng r = {0x5eed};
    static u8 junk[4 + MII_DB_MAX * MII_RECORD_SIZE];
    int accepted = 0, bad_parts = 0;
    for (int trial = 0; trial < 400; trial++) {
        int len = trial % 3 == 0 ? rng_int(&r, (int)sizeof junk + 1) : (int)sizeof junk;
        for (int i = 0; i < (int)sizeof junk; i++) junk[i] = (u8)rng_u32(&r);
        if (trial % 7 == 0) memset(junk, 0xff, sizeof junk);
        if (trial % 2 == 0) memcpy(junk, "RNOD", 4);
        static Peb got[MII_DB_MAX];
        int k = mii_parse_db(junk, len, got, MII_DB_MAX);
        int slots = len >= 4 ? (len - 4) / MII_RECORD_SIZE : 0;
        if (k > slots) bad_parts++;
        for (int i = 0; i < k; i++) {
            const Peb* q = &got[i];
            if (q->skin >= PEB_SKINS || q->outfit >= PEB_OUTFITS || q->body >= PEB_BODIES || q->eyes >= PEB_EYES ||
                q->brows >= PEB_BROWS || q->mouth >= PEB_MOUTHS || q->hair >= PEB_HAIRS ||
                q->hair_color >= PEB_HAIR_COLORS || q->hat >= PEB_HATS || q->name[10] != 0)
                bad_parts++;
        }
        accepted += k;
    }
    test_expect(bad_parts == 0, "mii: malformed input produced %d bad pebs", bad_parts);
    // a truncated copy of the good database keeps only whole records
    for (int cut = 0; cut <= (int)sizeof db; cut += 11)
        test_expect(mii_parse_db(db, cut, out, 4) <= 2, "mii: truncated db at %d", cut);
    test_expect(mii_parse_db(db, 4 + MII_RECORD_SIZE - 1, out, 4) == 0, "mii: a cut record is rejected");
    // repeated nand reads must hand every byte back
    u32 before = pebs_mem_used();
    int real = 0;
    for (int i = 0; i < 20; i++) real = mii_import_from_wii(out, 4);
    test_expect(pebs_mem_used() == before, "mii: import leaked %d bytes", (int)(pebs_mem_used() - before));
    test_log("mii selftest done: parsed %d synthetic, 400 junk images gave %d records, %d from nand", n, accepted, real);
}
