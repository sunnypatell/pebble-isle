// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// mode=miitest: imports the nand mii database through the same isfs path a console uses,
// logs every record and the peb it became, checks ranges and leaks, then shows the
// imported cast as portrait pages. tools/dtest.py --mii-db puts a database on the nand.
// script keys: mii_status=<ok|missing|bad_size|bad_magic|bad_crc>  mii_count=<n>
//              expect_region=<jp|us|eu|kr>  expect_tv=<ntsc|pal|mpal|eurgb60>  expect_scan=<i|p>  expect_hz=<50|60>
#include "app.h"
#include "draw2d.h"
#include "gfx.h"
#include "mem.h"
#include "mii_import.h"
#include "test.h"

#include <stddef.h>
#include <stdio.h>

#define COLS 6
#define ROWS 2
#define PER_PAGE (COLS * ROWS)
#define PAGE_FRAMES 8

static MiiRecord s_rec[MII_DB_SLOTS];
static Peb s_peb[MII_DB_SLOTS];
static int s_n, s_pages;
static MiiDbStatus s_st;

// peb fields for the log and the range check: name, offset, min, max
typedef struct { const char* name; u8 off; s8 lo; u8 hi; } PebField;
#define PU(f, n) {#f, offsetof(Peb, f), 0, (n) - 1}
#define PS(f) {#f, offsetof(Peb, f), PEB_ADJ_MIN, PEB_ADJ_MAX}
static const PebField PEB_FIELDS[] = {
    PU(skin, PEB_SKINS), PU(outfit, PEB_OUTFITS), PU(body, PEB_BODIES), PU(eyes, PEB_EYES), PU(brows, PEB_BROWS),
    PU(mouth, PEB_MOUTHS), PU(hair, PEB_HAIRS), PU(hair_color, PEB_HAIR_COLORS), PU(hat, PEB_HATS),
    PU(height, 256), PU(width, 256), PU(extra, 128),
#ifdef PI_PEBS_V2_H
    PU(face, PEB_FACES), PU(nose, PEB_NOSES), PU(facial_hair, PEB_FACIAL_HAIRS), PU(glasses, PEB_GLASSES),
    PU(eye_color, PEB_EYE_COLORS), PS(eye_size), PS(eye_y), PS(eye_gap), PS(eye_tilt), PS(brow_size), PS(brow_y),
    PS(brow_gap), PS(brow_tilt), PS(nose_size), PS(nose_y), PS(mouth_size), PS(mouth_y), PU(flags, 256),
#endif
};
#undef PU
#undef PS
#define NPF ((int)(sizeof PEB_FIELDS / sizeof PEB_FIELDS[0]))

static int peb_value(const Peb* p, const PebField* f) {
    const u8* b = (const u8*)p + f->off;
    return f->lo < 0 ? *(const s8*)b : *b;
}

static void log_record(const MiiRecord* m, const Peb* p) {
    char buf[400];
    int k = snprintf(buf, sizeof buf, "mii slot=%d id=%08x name=%s f=", m->slot, (unsigned)m->mii_id, m->name);
    for (int i = 0; i < MF_COUNT && k < (int)sizeof buf - 8; i++)
        k += snprintf(buf + k, sizeof buf - k, i ? ",%d" : "%d", m->f[i]);
    test_log("%s", buf);
    k = snprintf(buf, sizeof buf, "peb slot=%d name=%s", m->slot, p->name);
    for (int i = 0; i < NPF && k < (int)sizeof buf - 24; i++)
        k += snprintf(buf + k, sizeof buf - k, " %s=%d", PEB_FIELDS[i].name, peb_value(p, &PEB_FIELDS[i]));
    test_log("%s", buf);
}

static bool peb_in_range(const Peb* p) {
    for (int i = 0; i < NPF; i++) {
        int v = peb_value(p, &PEB_FIELDS[i]);
        if (v < PEB_FIELDS[i].lo || v > PEB_FIELDS[i].hi) return false;
    }
    if (p->name[sizeof p->name - 1] || !p->name[0]) return false;
    for (int i = 0; p->name[i]; i++)
        if ((u8)p->name[i] < 0x20 || (u8)p->name[i] > 0x7e) return false;
#ifdef PI_PEBS_V2_H
    Peb q = *p;
    peb_sanitize(&q);
    if (memcmp(&q, p, sizeof q)) return false;
#endif
    return true;
}

// the console the game believes it runs on: region drives mii name scripts, tv mode the picture
static void check_console(void) {
    static const char* REGION[] = {"jp", "us", "eu", "kr", "cn"};
    static const char* TV[] = {"ntsc", "pal", "mpal", "debug", "debug_pal", "eurgb60"};
    s32 region = CONF_GetRegion();
    u32 tv = g_rmode->viTVMode >> 2, scan = g_rmode->viTVMode & 3;
    const char* rn = region >= 0 && region < 5 ? REGION[region] : "?";
    const char* tn = tv < 6 ? TV[tv] : "?";
    const char* sn = scan == VI_PROGRESSIVE ? "p" : "i";
    test_log("console: region=%s area=%d video=%d language=%d eurgb60=%d progressive=%d -> %s %s %dx%d xfb %d lines, %d hz",
             rn, (int)CONF_GetArea(), (int)CONF_GetVideo(), (int)CONF_GetLanguage(), (int)CONF_GetEuRGB60(),
             (int)CONF_GetProgressiveScan(), tn, sn, g_rmode->fbWidth, g_rmode->efbHeight, g_rmode->xfbHeight, gfx_refresh_hz());
    const char* want;
    if (*(want = test_get("expect_region", ""))) test_expect(!strcmp(want, rn), "miitest: region %s, want %s", rn, want);
    if (*(want = test_get("expect_tv", ""))) test_expect(!strcmp(want, tn), "miitest: tv %s, want %s", tn, want);
    if (*(want = test_get("expect_scan", ""))) test_expect(!strcmp(want, sn), "miitest: scan %s, want %s", sn, want);
    int hz = test_get_int("expect_hz", 0);
    if (hz) test_expect(gfx_refresh_hz() == hz, "miitest: %d hz, want %d", gfx_refresh_hz(), hz);
}

static void enter(void) {
    test_exempt_frame();
    check_console();
    mii_selftest();

    size_t before = pi_heap_used();
    // mii_src=card reads the database a player put on the sd card or usb drive instead of the console's
    bool card = !strcmp(test_get("mii_src", "wii"), "card");
    s_n = card ? mii_read_card(s_rec, MII_DB_SLOTS, &s_st) : mii_read_wii(s_rec, MII_DB_SLOTS, &s_st);
    // the studio reimports whenever it opens: same answer, no bytes kept
    for (int k = 0; k < 3; k++) {
        static MiiRecord again[MII_DB_SLOTS];
        MiiDbStatus st2;
        int n2 = card ? mii_read_card(again, MII_DB_SLOTS, &st2) : mii_read_wii(again, MII_DB_SLOTS, &st2);
        test_expect(n2 == s_n && st2 == s_st && !memcmp(again, s_rec, sizeof again), "miitest: reimport %d matches", k);
    }
    test_expect(pi_heap_used() == before, "miitest: import leaked %d bytes", (int)(pi_heap_used() - before));

    int bad = 0;
    for (int i = 0; i < s_n; i++) {
        mii_to_peb(&s_rec[i], &s_peb[i]);
        log_record(&s_rec[i], &s_peb[i]);
        if (!peb_in_range(&s_peb[i])) {
            bad++;
            test_log("miitest: slot %d peb out of range", s_rec[i].slot);
        }
        test_digest(&s_rec[i], sizeof s_rec[i]);
        test_digest(&s_peb[i], sizeof s_peb[i]);
    }
    test_expect(bad == 0, "miitest: %d pebs out of range", bad);
    const char* want = test_get("mii_status", "");
    if (*want) test_expect(!strcmp(want, mii_status_name(s_st)), "miitest: status %s, want %s", mii_status_name(s_st), want);
    int want_n = test_get_int("mii_count", -1);
    if (want_n >= 0) test_expect(s_n == want_n, "miitest: %d miis, want %d", s_n, want_n);
    test_log("miitest: status=%s count=%d", mii_status_name(s_st), s_n);
    s_pages = s_n ? (s_n + PER_PAGE - 1) / PER_PAGE : 1;
}

static void draw(void) {
    int frame = (int)(app_scene_time() * 60.0f + 0.5f);
    int page = frame / PAGE_FRAMES;
    if (page >= s_pages) page = s_pages - 1;
    gfx_clear_color(rgb(236, 240, 246));
    d2_begin();
    float sx = UI_SAFE_X + 8, sw = UI_W - 2 * sx;
    text_font(FONT_DISPLAY);
    text_drawf(sx, UI_SAFE_Y + 30, 30, ALIGN_LEFT, rgb(36, 44, 60), NO_OUTLINE, "MIIS ON THIS WII");
    text_font(FONT_UI);
    text_drawf(sx + sw, UI_SAFE_Y + 28, 17, ALIGN_RIGHT, rgb(96, 104, 120), NO_OUTLINE, "%d imported  |  database %s  |  page %d of %d",
               s_n, mii_status_name(s_st), page + 1, s_pages);
    d2_rect(sx, UI_SAFE_Y + 40, sw, 2, rgb(41, 182, 236));
    if (!s_n) {
        text_draw("No Miis to import", UI_W * 0.5f, 250, 26, ALIGN_CENTER, rgb(60, 68, 84), NO_OUTLINE);
    }
    float cw = sw / COLS, top = UI_SAFE_Y + 58, ch = (UI_H - UI_SAFE_Y - top) / ROWS;
    for (int k = 0; k < PER_PAGE; k++) {
        int i = page * PER_PAGE + k;
        if (i >= s_n) break;
        float x = sx + (k % COLS) * cw, y = top + (k / COLS) * ch;
        float pw = cw - 12, ph = ch - 40;
        d2_shadow(x + 6, y + 4, pw, ph, 6, 8, rgba(0, 20, 60, 40));
        d2_rrect(x + 6, y, pw, ph, 6, WHITE);
        peb_portrait(&s_peb[i], FACE_AUTO, x + 6, y, pw, ph, 0);
        text_draw(s_peb[i].name, x + cw * 0.5f, y + ph + 20, 17, ALIGN_CENTER, rgb(36, 44, 60), NO_OUTLINE);
        text_drawf(x + cw * 0.5f, y + ph + 36, 12, ALIGN_CENTER, rgb(120, 128, 142), NO_OUTLINE, "slot %d", s_rec[i].slot + 1);
    }
    if (!test_active()) return;
    if (frame % PAGE_FRAMES == PAGE_FRAMES / 2) {
        char shot[24];
        snprintf(shot, sizeof shot, "miis_p%02d", page + 1);
        test_shot(shot);
    }
    if (frame >= s_pages * PAGE_FRAMES) test_finish(true, NULL);
}

const Scene scene_miitest = {"miitest", enter, NULL, draw, NULL};
