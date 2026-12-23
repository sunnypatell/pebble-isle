// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_FLOW_H
#define PI_FLOW_H

// match flow shared by free play and party mode: who is playing, which game is
// next, the last result and the party scoreboard.

#include "ui.h"
#include "../core/progress.h"

#define PARTY_MAX_GAMES 16

typedef struct {
    bool party;
    int  lead_pad;                    // remote that drives the shared menus
    MatchSetup setup;                 // lineup for every match in this session
    int  src[MAX_PLAYERS];            // human pick: >=0 roster index, <=-2 sample (-2 - i), -1 none
    int  game;                        // g_games index of the current/next match
    // party
    int  order[PARTY_MAX_GAMES];
    int  length, round;               // games in this party, index of the current one
    int  points[MAX_PLAYERS], prev_points[MAX_PLAYERS], wins[MAX_PLAYERS];
    // last finished match
    MatchResult res;
    int  place[MAX_PLAYERS];
    int  gained[MAX_PLAYERS];
    bool new_record;
    Medal medal;
    bool has_result;
    // session bits
    bool fresh;                       // players screen starts over (the save was erased)
    int  made, made_by;               // roster slot + 1 of a peb just made in the studio, and whose remote did it
    Peb  made_peb;
    bool solo;                        // a solo challenge run: setup is P1 alone, lineup saved below
    bool rematch;                     // play again: cpus are ready at once on the intro
    MatchSetup lineup;                // the chosen lineup while a solo run borrows setup
    u32  sat_down;                    // seats taken between games: the players screen has yet to hear of them
    int  variant[16];                 // last way to play picked per game, for this session
} Flow;

extern Flow g_flow;

extern const Scene scene_title, scene_menu, scene_players, scene_freeplay, scene_intro, scene_match,
    scene_results, scene_standings, scene_ceremony, scene_records, scene_options, scene_credits;

const GameDef* flow_game(void);
const char* flow_goal(void);        // what wins the current game with this lineup
void flow_begin_session(bool party, int lead_pad);
void flow_made_peb(int slot, int pad);       // the player who made it finds it picked on the players screen
// checks player count limits for a game (with the current lineup)
bool flow_game_fits(const GameDef* g, int count);
void flow_party_range(int* lo, int* hi);
void flow_freeplay_range(int* lo, int* hi);
void flow_party_start(int length);
void flow_play(int game_index);                 // fresh seed, then the intro card
void flow_finish_match(const MatchResult* r);   // places, points, records, saves
void flow_keep_run(const MatchResult* r);      // records and medals of a solo run left early
bool flow_last_game(void);          // of a party: it counts double
int  flow_party_points(int place, int count);
int  flow_champion(void);           // first champion (lowest seat among the tied)
int  flow_champions(void);          // bitmask: points, then first places; still tied = shared title
void flow_play_solo(int game_index); // the game's solo challenge with P1 alone
void flow_end_solo(void);           // restore the lineup after a solo run
int  flow_spare(u32 down);          // a remote without a seat that pressed any of these (0: any), or -1
bool flow_step_in(int seat, u32 down);   // such a remote takes over a seat whose own one is gone
int  flow_cpu_seat(void);           // the first seat a cpu plays, or -1
bool flow_sit_down(u32 down);       // such a remote takes that one, with its peb and its points
// the sd card, for the screens. a save reaches it in the background: flow_saving while it is on its way,
// then flow_save_failed is true once if it did not go through
bool flow_card(void);
bool flow_restored(void);
bool flow_save(void);               // false: no card
bool flow_saving(void);
bool flow_save_failed(void);
const char* flow_quit_note(void);   // what quitting now means for the player's progress
// one-line goal toward the next medal ("Beat Hard CPUs for Gold")
void flow_medal_goal(const GameDef* g, char* out, int n);

// the friends on the beach behind the title and the main menu
void life_cast_shadows(void);       // poses everyone; before the scene's first gfx_camera
void life_draw(void);
V3   life_beach_center(void);
V3   life_sea_dir(void);
void life_cheer(void);
void life_menu_camera(Camera* c, float t);

// the place and the light of the game picked: behind its card, and round the podium after it
TimeOfDay venue_time(void);
void venue_push(float k);           // 0..1: the card's camera sets off for the place

// a game's control lines in one column and one size. t reveals them in turn, still freezes the icons
void goals_draw(const GameDef* g, float x, float y, float w, float rh, float t, int from);   // solo: the best (0) and the next medal (1)
void howto_draw(const GameDef* g, float x, float y, float w, float h, float size, float t, float a, bool still);

// about card (options and pause): who made the game, version, build, credits
void about_open(void);
bool about_active(void);
void about_update(void);
void about_draw(void);

// flow autotest bot (mode=flow)
bool bot_on(void);
void bot_tick(void);
// set by the scenes so the bot can read their state
extern int g_bot_freeplay_focus;
extern bool g_bot_paused, g_bot_title_nudge;

#endif
