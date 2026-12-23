// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the sample cast: hand-designed everyday people who play as cpus, fill crowds and
// stand around the resort. each one is a deliberate look, not a random roll
#include "crowd.h"
#include "pebs_internal.h"
#include "mii_import.h"

// extras
#define BL PEB_EXTRA_BLUSH
#define FR PEB_EXTRA_FRECKLES
#define GL PEB_EXTRA_GLASSES
#define MU PEB_EXTRA_MUSTACHE
#define BE PEB_EXTRA_BEARD
#define ST PEB_EXTRA_STUBBLE
#define LI PEB_EXTRA_LINES

// outfits: 0 red 1 orange 2 yellow 3 green 4 sky 5 blue 6 pink 7 purple 8 white 9 charcoal 10 gold 11 iridescent
// bodies: 0 tee + shorts, 1 polo + chinos, 2 track jacket + track pants
// hair: 0 none 1 short 2 bob 3 ponytail 4 side part 5 long 6 bun 7 curls 8 spiky 9 mohawk
// hair colors: 0 black 1 dark brown 2 brown 3 auburn 4 ginger 5 blonde 6 grey 7 white 8 blue 9 pink
// hats: 0 none 1 cap 2 beanie 3 sun hat 4 headband 5 bow 6 flower crown 7 headphones 8 party hat 9 crown
// fields: name, skin, outfit, body, eyes, brows, mouth, hair, hair color, hat, height, width, extra
static const Peb CAST[] = {
    {"Marco",  3, 5, 2, 0, 3, 2, 1, 1, 1, 150, 165, ST},              // the coach
    {"Dana",   5, 8, 1, 3, 0, 0, 6, 0, 4, 122, 132, 0},               // chef, bandana and bun
    {"Walt",   1, 2, 1, 4, 4, 0, 0, 7, 0,  96, 158, GL | MU | LI},    // grandpa
    {"Kai",    4, 9, 0, 0, 3, 2, 8, 8, 7, 152, 118, 0},               // dj
    {"Leilani",3, 4, 0, 2, 0, 1, 5, 5, 0, 136, 112, FR},              // surfer
    {"Priya",  4, 5, 1, 5, 0, 0, 2, 0, 0, 126, 116, GL},              // office worker
    {"Jonas",  0, 9, 0, 3, 3, 2, 9, 9, 0, 162, 118, ST},              // punk
    {"Nadia",  2, 4, 1, 0, 2, 0, 3, 1, 0, 126, 120, 0},               // nurse
    {"Bruno",  4, 0, 2, 3, 1, 3, 1, 0, 2, 168, 226, BE | MU},         // mechanic
    {"Yuki",   1, 8, 2, 2, 2, 3, 4, 0, 0, 100, 100, GL},              // student
    {"Rosa",   3, 3, 1, 4, 0, 0, 6, 6, 3, 104, 142, LI},              // gardener
    {"Femi",   6, 1, 0, 0, 1, 1, 1, 0, 4, 172, 116, 0},               // sprinter
    {"Greta",  0, 7, 1, 4, 0, 0, 6, 7, 0,  90, 132, GL | LI | BL},    // grandma
    {"Omar",   5, 9, 1, 3, 1, 3, 4, 0, 0, 156, 152, MU},              // businessman
    {"Hana",   1, 7, 0, 6, 2, 1, 2, 9, 0, 110, 104, 0},               // gamer
    {"Theo",   2, 8, 1, 0, 2, 3, 1, 2, 0, 140, 140, GL},              // accountant
    {"Lucia",  2, 2, 0, 3, 0, 4, 3, 3, 1, 142, 110, 0},               // tennis pro
    {"Abe",    2, 3, 1, 4, 4, 0, 0, 6, 2, 134, 172, BE | MU | LI},    // fisherman
    {"Mei",    1, 0, 0, 5, 0, 0, 6, 0, 6, 116, 108, FR},              // painter
    {"Diego",  4, 5, 2, 0, 3, 4, 8, 0, 0, 150, 130, 0},               // striker
    {"Ruth",   0, 0, 1, 0, 0, 3, 2, 6, 0, 114, 126, GL | LI},         // librarian
    {"Ivan",   0, 9, 0, 3, 1, 3, 0, 1, 0, 176, 246, BE | MU},         // weightlifter
    {"Zara",   5, 10, 0, 6, 0, 5, 5, 5, 0, 142, 104, 0},              // influencer, gold
    {"Ben",    1, 3, 0, 0, 1, 0, 1, 2, 1, 146, 178, ST},              // weekend dad
    {"Aiko",   0, 11, 0, 7, 2, 4, 3, 9, 5, 120, 100, 0},              // pop star
    {"Oscar",  3, 10, 1, 4, 4, 0, 1, 7, 9, 130, 172, MU | LI},        // island mayor
    {"Noor",   4, 4, 1, 3, 2, 2, 5, 0, 0, 136, 110, 0},               // journalist
    {"Ken",    1, 5, 1, 0, 1, 3, 4, 0, 0, 140, 126, GL},              // commuter
    {"Vera",   2, 6, 2, 4, 0, 0, 6, 2, 0, 136, 100, 0},               // yoga teacher
    {"Hugo",   0, 2, 2, 2, 0, 1, 1, 4, 1, 146, 104, FR},              // cyclist
    {"Asha",   5, 8, 1, 5, 0, 0, 3, 0, 0, 130, 114, GL},              // doctor
    {"Tomas",  2, 1, 0, 3, 1, 2, 6, 2, 0, 150, 122, BE | MU},         // barista
    {"June",   1, 6, 1, 0, 0, 0, 1, 7, 3, 108, 142, GL | LI},         // golfer
    {"Rafa",   5, 0, 0, 3, 1, 4, 1, 0, 0, 166, 152, ST},              // lifeguard
    {"Elena",  0, 9, 2, 3, 0, 3, 2, 3, 0, 124, 110, GL},              // scientist
    {"Yusuf",  4, 2, 1, 4, 1, 0, 1, 0, 1, 134, 178, MU},              // taxi driver
    {"Mila",   0, 4, 0, 2, 2, 2, 5, 4, 2, 124, 100, FR},              // skater
    {"Otto",   2, 5, 2, 4, 4, 0, 0, 7, 2, 140, 184, BE | MU | LI},    // old sailor
    {"Cleo",   6, 6, 0, 5, 0, 1, 6, 0, 0, 142, 96, 0},                // dancer
    {"Dev",    5, 3, 2, 0, 1, 3, 1, 0, 0, 140, 126, GL | ST},         // programmer
    {"Ingrid", 0, 1, 1, 0, 2, 0, 3, 5, 0, 146, 120, FR},              // hiker
    {"Malik",  7, 5, 0, 3, 1, 4, 1, 0, 4, 210, 126, 0},               // basketball pro
    {"Lena",   1, 2, 0, 5, 0, 1, 2, 5, 0, 114, 146, BL},              // baker
    {"Luca",   2, 9, 0, 3, 3, 2, 5, 0, 0, 156, 108, ST},              // guitarist
    {"Tess",   3, 0, 0, 6, 2, 4, 4, 2, 8, 120, 114, 0},               // party host
    {"Felix",  0, 3, 1, 2, 2, 3, 4, 4, 0, 118, 100, GL | FR},         // chess club
    {"Amara",  7, 1, 2, 0, 0, 3, 3, 0, 4, 160, 100, 0},               // marathoner
    {"Leo",    5, 4, 0, 4, 1, 0, 7, 1, 0, 146, 120, ST},              // beachcomber
};

static const char* ROLES[] = {
    "Coach",
    "Chef",
    "Grandpa",
    "DJ",
    "Surfer",
    "Office worker",
    "Punk",
    "Nurse",
    "Mechanic",
    "Student",
    "Gardener",
    "Sprinter",
    "Grandma",
    "Businessman",
    "Gamer",
    "Accountant",
    "Tennis pro",
    "Fisherman",
    "Painter",
    "Striker",
    "Librarian",
    "Weightlifter",
    "Influencer",
    "Weekend dad",
    "Pop star",
    "Island mayor",
    "Journalist",
    "Commuter",
    "Yoga teacher",
    "Cyclist",
    "Doctor",
    "Barista",
    "Golfer",
    "Lifeguard",
    "Scientist",
    "Taxi driver",
    "Skater",
    "Old sailor",
    "Dancer",
    "Programmer",
    "Hiker",
    "Basketball pro",
    "Baker",
    "Guitarist",
    "Party host",
    "Chess club",
    "Marathoner",
    "Beachcomber",
};

int peb_sample_count(void) { return ARRAY_LEN(CAST); }

const char* peb_sample_role(int i) {
    int n = ARRAY_LEN(ROLES);
    return ROLES[((i % n) + n) % n];
}

const Peb* peb_sample(int i) {
    int n = ARRAY_LEN(CAST);
    return &CAST[((i % n) + n) % n];
}

// ------------------------------------------------------------------ guests
// cpu players and crowds: the console's own miis first (read once, into a fixed table), then
// the sample cast. the nand read happens on the first call, which belongs in a loading frame
static Peb s_guests[MII_DB_MAX];
static int s_nguests = -1;

static void guests_load(void) {
    if (s_nguests >= 0) return;
    s_nguests = mii_import_from_wii(s_guests, MII_DB_MAX);
    for (int i = 0; i < s_nguests; i++) peb_sanitize(&s_guests[i]);
}

int peb_guest_count(void) {
    guests_load();
    return s_nguests + peb_sample_count();
}

const Peb* peb_guest(int i) {
    guests_load();
    int n = s_nguests + peb_sample_count();
    i = ((i % n) + n) % n;
    return i < s_nguests ? &s_guests[i] : peb_sample(i - s_nguests);
}

// ------------------------------------------------------------------ the owner
// sunny: tousled near-black waves with a messy fringe, thick straight brows set low, calm dark eyes,
// full lips, a chin goatee over a faint moustache shadow, studs in both ears, a black zip
// jacket open over a heather grey tee
static const Peb OWNER = {
    "Sunny", 3, 12, 3, 4, 6, 6, 12, 0, 0, 160, 120, 0,
    2, 0, 6, 0, 1,
    0, -1, 0, 0,
    3, -3, 0, 0,
    1, 0,
    5, 0,
    PEB_FLAG_EARRINGS,
};

const Peb* peb_owner(void) { return &OWNER; }
