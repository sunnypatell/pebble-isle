// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_GAME_H
#define PI_GAME_H

#include "common.h"
#include "audio.h"
#include "pebs.h"

bool match_resumed(void);           // true during the first step after a pause

// one participant per slot. slot i always uses PLAYER_COLORS[i] for its cursor/hud.
typedef struct {
    int  count;                     // participants, 1..4 (cpu slots fill up to count)
    bool human[MAX_PLAYERS];
    int  pad[MAX_PLAYERS];          // wii remote channel of each human slot
    Peb  peb[MAX_PLAYERS];          // appearance of each slot
    int  cpu_skill;                 // 0 easy, 1 normal, 2 hard
    u32  seed;
    bool party;                     // part of a party run (shorter intros)
    int  variant;                   // index into GameDef.variants (0 when the game has none)
} MatchSetup;

// a way to play a game (teams or free-for-all, a song, a course), picked on the intro card
typedef struct {
    const char* name;               // "Two teams"
    const char* note;               // one short line under the name
    u8 min_players, max_players;    // offered only to lineups in this range
} GameVariant;

typedef struct {
    int  score[MAX_PLAYERS];        // higher is better; places are derived from this
    char label[MAX_PLAYERS][24];    // what the results screen prints, e.g. "63%", "1,250 pts"
    char stat_name[24];             // column header, e.g. "Territory"
    int  record_score;              // best single human score to submit as a record, or -1
} MatchResult;

typedef struct GameDef {
    const char* id;                 // matches src/games/<id>/, also the save key
    const char* title;
    const char* tagline;            // one-line pitch for the menu card
    // control lines; a leading glyph token draws a button icon:
    // [PTR] [A] [B] [1] [2] [+] [-] [SHAKE] [TILT] [DPAD]
    const char* howto[4];
    GXColor     color;              // theme color for cards and banners
    MusicId     music;
    int         min_players, max_players;
    void (*init)(const MatchSetup* setup);
    bool (*update)(void);           // one fixed 1/60 s step; true once the match and its outro are over
    void (*draw)(void);             // whole frame: 3d plus the game's own hud
    void (*results)(MatchResult* out);
    void (*shutdown)(void);         // free everything allocated in init
    void (*draw_icon)(float cx, float cy, float size, float t);  // 2d emblem for menus
    // optional: prints a record_score / medal target in the game's own units ("12 of 20", "1:23.45").
    // NULL falls back to the plain number
    void (*format_score)(int score, char* out, int out_size);
    // optional: ways to play, ended by a {NULL} entry. the intro card offers the ones that fit
    // the lineup when there are two or more; the game reads MatchSetup.variant
    const GameVariant* variants;
    // true: the pause menu holds the song where it is instead of ducking it (a chart is locked to it)
    bool hold_music_on_pause;
    bool own_music;                 // init starts its songs itself
    const char* record_name;        // optional: NULL reads "Solo best", a record any match can set has its own
    const char* goal;               // what wins, for the intro card: one or two short sentences
    const char* goal_solo;          // the same for one player alone, NULL when it reads the same
} GameDef;

extern const GameDef* const g_games[];
extern const int g_game_count;
const GameDef* game_find(const char* id);

bool game_variant_fits(const GameDef* g, int v, int count);
// the first variant at or after want (stepping by dir, wrapping) that fits the lineup, -1 if none
int  game_variant_next(const GameDef* g, int want, int dir, int count);
int  game_variant_choices(const GameDef* g, int count);   // how many fit the lineup

// places from scores, ties share a place (1-based)
void match_places(const MatchResult* r, int count, int place_out[MAX_PLAYERS]);

#endif
