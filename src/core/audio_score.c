// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// the pebble isle score: city-pop / fusion / sports-anthem, all original.
// the main motif (a pickup climbing 5-1-2-3, a leap to 5, then a tumbling 2-1-6) opens
// TITLE, is re-harmonised as bossa for MENU, quoted in RESULTS and crowned in FINALE.
#include "audio_score.h"
#include <stddef.h>

#define P(patch, vol, pan, rev, dly) {patch, vol, pan, rev, dly, 0, 0, 0, 0, 0}
#define PL(patch, vol, pan, rev, dly) {patch, vol, pan, rev, dly, 0, 0, 0, 0, 1}
#define PR(patch, vol, pan, rev, dly, lo, hi) {patch, vol, pan, rev, dly, 0, 0, lo, hi, 0}
#define PM(patch, vol, pan, rev, dly, glide) {patch, vol, pan, rev, dly, 1, glide, 0, 0, 1}
// a stem that crossfades with music_set_layer (1 = intensity, 2 = calm-only)
#define PX(patch, vol, pan, rev, dly, lo, hi, layer) {patch, vol, pan, rev, dly, 0, 0, lo, hi, 0, layer}
// an intensity stem that plays one line, over the chords, right through the song
#define PS(patch, vol, pan, rev, dly, lo, hi, all) {patch, vol, pan, rev, dly, 0, 0, lo, hi, 0, 1, all}

// the theme's first seven bars (bar 8 is written per section). transposed with kN.
#define THEME7 "r c f g a4 >c< a | g4 f4 d4. c | r d g a b-4 >d< b- | a4 g4 e2 |" \
               " r d f g a4 >c d< | >c4.< a f+4 a4 | b-4. a g4 e4 |"
#define THEME_CHORDS "F^9 | Dm9 | Gm9 | C9sus4 C7 | Bb^9 | Am7 D7b9 | Gm9 C13 |"

// shared grooves (16 steps per bar)
#define GROOVE_POP  "k:x.....x.x....... s:....X..,.,..X.., h:x,o,x,o,x,o,x,o,"

// ============================================================ TITLE (f major, 100 bpm)
enum { T_EP, T_FL, T_GT, T_STR, T_BS, T_DR, T_BR, T_MAR, T_BEL, T_LD };

static const SecDef k_title[] = {
    {"intro", 4, "Bb^9 | Am7 | Gm9 | C9sus4 C7", {
        [T_FL]  = "m:o5 l4 v82 q8 d1 | c1 | <b-2> d2 | f2 e2 |",
        [T_EP]  = "p:v66",
        [T_STR] = "p:v56",
        [T_BEL] = "m:o6 l8 v58 r2 r f a >c< | r1 | r1 | r1 |",
        [T_BS]  = "b:v74 @8 1------- 1------- 1------- 1---1-b-",
        [T_DR]  = "d:@16 z:................|................|,.,.o.,.,.o.,.o.|o.o.o.o.o.oxoxox !q:........o..o.x.. !Q:..........o...x.",
    }},
    {"a1", 8, THEME_CHORDS " F^9 . Gm7 C7", {
        [T_EP]  = "m:o5 l8 v94 q7 " THEME7 " f2. r4 |",
        [T_GT]  = "s:v70 @8 d...d.du",
        [T_STR] = "p:v50",
        [T_BS]  = "b:@8 1..15-8b",
        [T_DR]  = "d:@16 k:x.....x.x....... r:....x.......x... h:,.o.,.o.,.o.,.o. z:,,o,,,o,,,o,,,o, !Q:............o.o.",
        [T_BEL] = "m:o6 l8 v52 r1 | r1 | r1 | r1 | r2 r d f a | r1 | r1 | r1 |",
    }},
    {"a2", 8, THEME_CHORDS " F^9 F7", {
        [T_FL]  = "m:o5 l8 v100 q7 " THEME7 " f2 r e- d c |",
        [T_EP]  = "p:v68 @8 X-.X----",
        [T_GT]  = "s:v88 @8 d.du.udu",
        [T_STR] = "p:v46",
        [T_BS]  = "b:@16 1..1..8.5..1.5.b",
        [T_DR]  = "d:@16 ^y:X " GROOVE_POP " q:..........o.o... Q:.......o.......o !H:..............x.",
        [T_MAR] = "a:v58 @8 .3.2.4.3",
        [T_BR]  = "p:v86 @8 ........|........|........|....X..x|........|........|........|....x.X-",
    }},
    {"b", 8, "Bb^9 | Am9 | Gm9 | F^9 | Eb^9 | Dm9 G13 | Gm9 C7 | Am7 . D7sus4 D7", {
        [T_FL]  = "m:o5 l8 v100 q8 >d4. c< a4 f4 | g4. a e2 | f4. g a4 b-4 | >c2.< r4 |"
                  " b-4. >c d2< | >c4.< a g4 b4 | b-2 a4 g4 | e2 g4 f+4 |",
        [T_EP]  = "p:v62",
        [T_STR] = "p:v70",
        [T_GT]  = "s:v72 @8 d...d.u.",
        [T_BS]  = "b:@8 1---5-3- 1---5-8-",
        [T_DR]  = "d:@16 k:x.........x..... c:........X....... h:x.o.x.o.x.o.x.o. q:......o.......o. Q:..............o. !t:........x.x..... !T:............x.x.",
        [T_BR]  = "p:v82 @8 ........|........|........|......xx|........|........|........|....X.x-",
        [T_BEL] = "m:o6 l8 v48 d2. r4 | r1 | r1 | r1 | <b-2.> r4 | r1 | r1 | r1 |",
    }},
    {"a3", 8, "G^9 | Em9 | Am9 | D9sus4 D7 | C^9 | Bm7 E7b9 | Am9 D13 | G^9", {
        [T_LD]  = "m:o5 l8 v104 q7 k2 " THEME7 " f2. r4 |",
        [T_EP]  = "m:o4 l8 v84 q7 k2 " THEME7 " f2. r4 |",
        [T_BR]  = "p:v92 @8 X.......|........|........|....X..x|X.......|........|........|X-------",
        [T_GT]  = "s:v92 @8 D.du.udu",
        [T_STR] = "p:v54",
        [T_BS]  = "b:@16 1..1..8.5..1.5.b",
        [T_DR]  = "d:@16 ^y:X " GROOVE_POP " j:..x...x...x...x. q:..........o.o... Q:.......o.......o !H:..............x.",
        [T_MAR] = "a:v54 @8 0213 2413",
        [T_BEL] = "m:o6 l8 v50 r2 r d g b | r1 | r1 | r1 | r1 | r1 | r1 | r1 |",
    }},
    {"turn", 2, "Gm9 | C9sus4 C7b9", {
        [T_FL]  = "m:o5 l8 v94 q8 b-4 a4 g4 f g | a4 f4 e2 |",
        [T_EP]  = "p:v70 @8 X...X...",
        [T_BR]  = "p:v90 @8 ........|X..x..X-",
        [T_GT]  = "s:v84 @8 d.du.udu",
        [T_STR] = "p:v58",
        [T_BS]  = "b:@8 1.2.3.5. 1...8.b.",
        [T_DR]  = "d:@16 " GROOVE_POP " !t:x.x.x.x......... !T:........x.x.x.x. !k:x.......x.....x. !s:................ !h:................",
    }},
};

static const SongDef s_title = {
    "title", "F", 100.0f, 0, 0.12f, 0.234f, 0.75f, 1.15f, 10, {
        [T_EP]  = PL(P_EPIANO, 0.78f, 0.0f, 0.18f, 0.10f),
        [T_FL]  = PM(P_FLUTE, 0.62f, -0.10f, 0.22f, 0.16f, 0.03f),
        [T_GT]  = PR(P_GUITAR, 0.62f, 0.36f, 0.10f, 0.0f, 52, 74),
        [T_STR] = PR(P_STRINGS, 0.30f, 0.0f, 0.40f, 0.0f, 55, 77),
        [T_BS]  = PR(P_FINGERBASS, 0.92f, 0.0f, 0.02f, 0.0f, 29, 0),
        [T_DR]  = P(P_DRUMS, 1.55f, 0.0f, 0.07f, 0.0f),
        [T_BR]  = PR(P_BRASS, 0.52f, -0.18f, 0.16f, 0.0f, 58, 76),
        [T_MAR] = PR(P_MARIMBA, 0.42f, -0.34f, 0.18f, 0.10f, 65, 84),
        [T_BEL] = PL(P_BELL, 0.30f, 0.32f, 0.34f, 0.20f),
        [T_LD]  = PM(P_LEAD, 0.52f, 0.06f, 0.20f, 0.16f, 0.04f),
    },
    k_title, 6, {0, 1, 2, 3, 4, 5, -1}, 1, 0x7171e,
};

// ============================================================ MENU (c major bossa, 92 bpm)
enum { M_VIB, M_FL, M_NY, M_EP, M_BS, M_DR, M_STR, M_BEL };

#define MENU_A_CHORDS "C^9 | Am9 | Dm9 | G9sus4 G7b9 | F^9 | Em7 A7b9 | Dm9 G13 | C^9 . Dm7 G7"
#define MENU_DRUMS "d:@16 r:x..x..x...x..x.. k:x.....x.x.....x. z:,,o,,,o,,,o,,,o, p:....o.......o..."

static const SecDef k_menu[] = {
    {"intro", 2, "C^9 | G9sus4 G7b9", {
        [M_NY]  = "s:v74 @16 C..c..c...c..c..",
        [M_BS]  = "b:@8 1--51--5",
        [M_DR]  = "d:@16 z:,,o,,,o,,,o,,,o, p:....o.......o...",
        [M_BEL] = "m:o6 l8 v50 r2 e g >c d< | r1 |",
    }},
    {"a", 8, MENU_A_CHORDS, {
        [M_VIB] = "m:o5 l8 v90 q7 k-5 " THEME7 " f2. r4 |",
        [M_NY]  = "s:v72 @16 C..c..c...c..c..",
        [M_EP]  = "p:v50",
        [M_BS]  = "b:@8 1--51--5",
        [M_DR]  = MENU_DRUMS,
    }},
    {"a2", 8, MENU_A_CHORDS, {
        [M_FL]  = "m:o5 l8 v90 q7 k-5 " THEME7 " f2. r4 |",
        [M_VIB] = "a:v56 @8 .2.3.1.4",
        [M_NY]  = "s:v74 @16 C..c..c...c..c..",
        [M_EP]  = "p:v46",
        [M_BS]  = "b:@8 1--51--5",
        [M_DR]  = MENU_DRUMS " !u:........x.x.x.x.",
    }},
    {"b", 8, "F^9 | Fm9 Bb13 | Em9 | A7b9 | Dm9 | G13 | Em7 A7b9 | Dm9 G7b9", {
        [M_FL]  = "m:o5 l8 v92 q8 a2. g4 | a-2 a-4 g4 | g2. f+4 | e4. f e4 c+4 |"
                  " d4. e f4 a4 | a2 b4 >d4< | g4 e4 g4 b-4 | a4 g4 f4 a-4 |",
        [M_STR] = "p:v58",
        [M_NY]  = "s:v70 @16 C..c..c...c..c..",
        [M_EP]  = "p:v44",
        [M_BS]  = "b:@8 1--51--5",
        [M_DR]  = MENU_DRUMS " e:x...x...x...x...",
        [M_BEL] = "m:o6 l8 v44 r1 | r1 | r1 | r1 | r1 | r2 r d g b | r1 | r1 |",
    }},
    {"a3", 8, MENU_A_CHORDS, {
        [M_VIB] = "m:o5 l8 v92 q7 k-5 " THEME7 " f2. r4 |",
        [M_EP]  = "m:o4 l8 v68 q7 k-5 " THEME7 " f2. r4 |",
        [M_NY]  = "s:v74 @16 C..c..c...c..c..",
        [M_STR] = "p:v40",
        [M_BS]  = "b:@8 1--51--5",
        [M_DR]  = MENU_DRUMS,
        [M_BEL] = "m:o6 l8 v44 r2 r e g >c< | r1 | r1 | r1 | r1 | r1 | r1 | r1 |",
    }},
};

static const SongDef s_menu = {
    "menu", "C", 92.0f, 0, 0.10f, 0.282f, 0.75f, 1.05f, 8, {
        [M_VIB] = PL(P_VIBES, 0.72f, 0.12f, 0.22f, 0.12f),
        [M_FL]  = PM(P_FLUTE, 0.55f, -0.12f, 0.24f, 0.14f, 0.03f),
        [M_NY]  = PR(P_NYLON, 0.62f, -0.30f, 0.12f, 0.0f, 52, 72),
        [M_EP]  = PR(P_EPIANO, 0.40f, 0.20f, 0.20f, 0.0f, 55, 76),
        [M_BS]  = PR(P_FINGERBASS, 0.85f, 0.0f, 0.02f, 0.0f, 28, 0),
        [M_DR]  = P(P_DRUMS, 1.15f, 0.0f, 0.08f, 0.0f),
        [M_STR] = PR(P_STRINGS, 0.30f, 0.0f, 0.42f, 0.0f, 57, 79),
        [M_BEL] = PL(P_BELL, 0.26f, 0.30f, 0.36f, 0.22f),
    },
    k_menu, 5, {0, 1, 2, 3, 4, -1}, 1, 0x3e4b, 1,
};

// ============================================================ PAINT (e dorian fusion-funk, 128 bpm)
enum { P_LD_, P_BR_, P_EG_, P_EP_, P_BS_, P_DR_, P_STR_, P_BEL_, P_TK_, P_SEQ_ };

#define PAINT_RIFF "e8 g a r b r >d e8 r d< b8 a g | f+8 r e f+8 a8 r g f+ e8. r8 |" \
                   " e8 g a r b r >d e8 r d< b8 a g | f+8 r e f+8 a8 r b >c+8< b a g8 |" \
                   " g8 b8 >d8 e8 d8< b8 g4 | f+8 a8 b8 >d8 c+8< b8 a4 |" \
                   " e8 g8 a8 b8 >c8 e8 d4< | d+8 f+8 a8 b8 >d4< r4 |"
#define PAINT_DRUMS "k:x.....x...x..... s:....X..o.o..X..o h:xoxoxoxoxoxoxoxo"
#define PAINT_GTR "s:v70 @16 d-x.x-u-d-x.x-u-"

static const SecDef k_paint[] = {
    {"intro", 4, "Em9 | A13 | Em9 | A13", {
        [P_BS_]  = "b:@16 1..8..1.x.1.5.8b",
        [P_EG_]  = PAINT_GTR,
        [P_DR_]  = "d:@16 k:x.....x...x..... h:xoxoxoxoxoxoxoxo s:................|................|....X.......X...|....X...o.X.XXXX !H:..............x.",
        [P_EP_]  = "p:v58 @16 ...x..x....x.x..",
    }},
    {"a", 8, "Em9 | A13 | Em9 | A13 | C^9 | Bm7 | Am9 | B7#9", {
        [P_LD_]  = "m:o5 l16 v104 q6 " PAINT_RIFF,
        [P_BR_]  = "m:o4 l16 v96 q6 " PAINT_RIFF,
        [P_BS_]  = "b:@16 1..8..1.x.1.5.8b",
        [P_EG_]  = PAINT_GTR,
        [P_EP_]  = "p:v60 @16 ...x..x....x.x..",
        [P_DR_]  = "d:@16 ^y:X " PAINT_DRUMS " !H:..............x.",
    }},
    {"b", 8, "C^9 | D/C | Bm7 | Em9 | Am9 | D13 | G^9 | B7#9", {
        [P_LD_]  = "m:o5 l8 v98 q7 e4. d e4 g4 | f+4. e f+4 a4 | b4. a f+4 d4 | e2. r4 |"
                   " >c4.< b a4 e4 | f+4. e d4 b4 | a4. b >d4< b4 | d+2 f+4 a4 |",
        [P_BR_]  = "p:v84 @8 ...x...x|........|...x...x|....X.x.|...x...x|........|...x..X-|........",
        [P_BS_]  = "b:@16 1..8..1.x.1.5.8b",
        [P_EG_]  = PAINT_GTR,
        [P_EP_]  = "p:v54 @16 ...x..x....x.x..",
        [P_DR_]  = "d:@16 " PAINT_DRUMS " q:..........o.o... !t:............x.x. !T:..............xx",
    }},
    {"c", 8, "C^9 | D/C | Bm7 | Em9 | C^9 | D/C | B7sus4 | B7#9", {
        [P_LD_]  = "m:o5 l8 v108 q7 g4 b >d e4 d4< | f+4 a >d e4 f+4< | >d4. c+< b4 a4 | b2. r4 |"
                   " g4 b >d g4 f+4< | >e4. d e4 f+4< | e4. f+ a4 e4 | d+2 r2 |",
        [P_BR_]  = "p:v90 @8 X---..x-",
        [P_STR_] = "p:v68",
        [P_BS_]  = "b:@16 1..1..8.5..1.5.b",
        [P_EG_]  = "s:v78 @16 d-x.x-u-d-x.x-u-",
        [P_EP_]  = "p:v54 @16 ...x..x....x.x..",
        [P_DR_]  = "d:@16 ^y:X " PAINT_DRUMS " j:..x...x...x...x. !H:..............x.",
        [P_BEL_] = "m:o6 l8 v50 r2 r g b >d< | r1 | r1 | r1 | r2 r g b >d< | r1 | r1 | r1 |",
    }},
    {"break", 4, "Em9 | Em9 | A13 | B7#9", {
        [P_BS_]  = "m:o2 l16 v104 q7 [e8 >e8< e >e< d e8 b >d< e8 b a g |]2 a8 >a8< a >a< g a8 >c+ e< a8 >g< a e |"
                   " b8 >b8< b >b< a b8 >d+ f+ a8 b r8< |",
        [P_BR_]  = "p:v94 @8 ...X...X|...X...X|...X...X|X.X.X.X.",
        [P_DR_]  = "d:@16 k:x.....x...x..... h:xoxoxoxoxoxoxoxo s:....X.......X... !s:....X...o.X.XXXX !k:x...x...x...x... !y:X...............",
    }},
    {"count", 2, "B7#9 | B7#9", {
        [P_BS_]  = "m:o1 l8 v100 q5 r2 e r r4 | e r r e b a b >d< |",
        [P_EG_]  = "s:v60 @16 ................|........x.x.xxxx",
        [P_DR_]  = "d:@16 k:........x.......|x.......x....... h:........x,x,x,x,|x,x,x,x,x,x,.... s:................|....o...X.x.XXXX",
    }},
    {"end", 2, "Em9 | Em9", {
        [P_BR_]  = "m:o4 l16 v108 q5 (egb) r8 (f+a>d<) r8 q8 (gb>df+<)2 r8 | r1 |",
        [P_LD_]  = "m:o5 l16 v104 q6 b r8 >d r8 q8 e2 r8 | r1 |",
        [P_BS_]  = "m:o2 l16 v110 q6 c r8 d r8 q8 <e2 r8 | r1 |",
        [P_EP_]  = "m:o4 l16 v70 q5 (b>e<) r8 (a>d<) r8 q8 (b>f+<)2 r8 | r1 |",
        [P_DR_]  = "d:@16 k:x..x..x.........|................ s:x..x..X.........|................ y:......X.........|................",
    }},
};

static const SongDef s_paint = {
    "paint", "Em", 128.0f, 0, 0.08f, 0.260f, 0.75f, 0.95f, 10, {
        [P_LD_]  = PM(P_LEAD, 0.66f, 0.10f, 0.14f, 0.12f, 0.025f),
        [P_BR_]  = PL(P_BRASS, 0.56f, -0.16f, 0.12f, 0.0f),
        [P_EG_]  = PR(P_EGUITAR, 0.70f, 0.42f, 0.06f, 0.0f, 60, 79),
        [P_EP_]  = PR(P_EPIANO, 0.56f, -0.36f, 0.14f, 0.0f, 55, 76),
        [P_BS_]  = PR(P_SLAPBASS, 0.86f, 0.0f, 0.02f, 0.0f, 28, 0),
        [P_DR_]  = P(P_DRUMS, 1.45f, 0.0f, 0.06f, 0.0f),
        [P_STR_] = PR(P_STRINGS, 0.30f, 0.0f, 0.36f, 0.0f, 59, 79),
        [P_BEL_] = PL(P_BELL, 0.26f, 0.30f, 0.30f, 0.18f),
        [P_TK_]  = PS(P_DRUMS, 1.00f, 0.22f, 0.06f, 0.0f, 0, 0, "d:@16 Q:x.....x.....x... q:...x.....x.x..xo j:..x...x...x...x."),
        [P_SEQ_] = PS(P_LEAD, 0.32f, -0.30f, 0.12f, 0.10f, 57, 74, "a:v84 @16 0120120112012012"),
    },
    k_paint, 7, {0, 1, 2, 3, 4, -1}, 1, 0x9a1, .count = 6, .end = 7,
};

// ============================================================ BUMPER (bb second-line funk, 120 bpm)
enum { U_TU, U_TP, U_TB, U_EP, U_DR, U_EG, U_TK, U_ORG };

#define BUMP_TUBA_A "o1 b-8. b- r8 o2 d8 f8 d8 f a- f8 | o2 b-8. a- r8 g8 f8 d8 e- d c8 |" \
                    " o2 e-8. e- r8 g8 b-8 g8 b- o3 d- o2 b-8 | o2 e-8. e- r8 d-8 c8 o1 b-8 a8 o2 c8 |" \
                    " o1 b-8. b- r8 o2 d8 f8 d8 f a- f8 | o1 g8. g r8 b8 o2 d8 f8 e8 d8 |" \
                    " o2 c8. c r8 e8 o1 f8. f r8 a8 | o1 b-8. b- r8 o2 d8 f8. f r8 e-8 |"
#define BUMP_A_CHORDS "Bb7 | Bb7 | Eb9 | Eb9 | Bb7 | G7#9 | C9 F13 | Bb7 F7"
#define BUMP_DRUMS "k:x..x....x..x.... s:,.o.X.o.,.o.X.oo e:x...x...x...x... j:..x...x...x...x."

static const SecDef k_bumper[] = {
    {"intro", 2, "Bb7 | F7", {
        [U_DR]  = "d:@16 s:,.o.X.o.,.o.X.oo k:x..x....x..x.... !s:o.o.o.o.x.x.X.X.",
        [U_TU]  = "m:l16 v96 q6 r1 | o1 f8. f r8 a8 o2 c8. c r8 e-8 |",
    }},
    {"a", 8, BUMP_A_CHORDS, {
        [U_TU]  = "m:l16 v100 q6 " BUMP_TUBA_A,
        [U_TP]  = "m:o4 l8 v100 q7 r4 f g b- >d c< b- | a- f r g f d f4 | r4 g b- >d- c< b- g | b-4. a- g4 f4 |"
                  " r4 f g b- >d f d< | f4 e- d b4 r4 | >c4< b- g a4 f4 | b-4 r d f e- c4 |",
        [U_TB]  = "p:v78 @8 ..X...X-",
        [U_EP]  = "p:v60 @8 .x.x.x.x",
        [U_DR]  = "d:@16 ^y:X " BUMP_DRUMS,
        [U_EG]  = "s:v52 @16 ..x...x...x...x.",
    }},
    {"b", 8, "Eb7 | Edim7 | Bb7/F | G7 | Cm7 | F7 | Bb7 | F7", {
        [U_TP]  = "m:o4 l8 v104 q7 g4. b- >d-4 c4< | b-4. g e4 g4 | f4. b- >d4 f4< | >e4. d< b4 g4 |"
                  " g4. b- >c4 e-4< | >d4. c< a4 f4 | b-4 >d4 f4 a-4< | >g4. f e-4 c4< |",
        [U_TB]  = "p:v70",
        [U_TU]  = "b:v96 @8 1..15.8b",
        [U_EP]  = "p:v56 @8 .x.x.x.x",
        [U_DR]  = "d:@16 " BUMP_DRUMS " !t:........x.x..... !T:............x.x.",
        [U_EG]  = "s:v50 @16 ..x...x...x...x.",
    }},
    {"a2", 8, BUMP_A_CHORDS, {
        [U_TU]  = "m:l16 v100 q6 " BUMP_TUBA_A,
        [U_TP]  = "m:o5 l8 v104 q7 r4 f g b- >d c< b- | a- f r g f d f4 | r4 g b- >d- c< b- g | b-4. a- g4 f4 |"
                  " r4 f g b- >d f d< | f4 e- d b4 r4 | >c4< b- g a4 f4 | b-4 r d f e- c4 |",
        [U_TB]  = "m:o4 l8 v90 q7 r4 f g b- >d c< b- | a- f r g f d f4 | r4 g b- >d- c< b- g | b-4. a- g4 f4 |"
                  " r4 f g b- >d f d< | f4 e- d b4 r4 | >c4< b- g a4 f4 | b-4 r d f e- c4 |",
        [U_EP]  = "p:v60 @8 .x.x.x.x",
        [U_DR]  = "d:@16 ^y:X " BUMP_DRUMS " Q:......o.......o.",
        [U_EG]  = "s:v52 @16 ..x...x...x...x.",
    }},
    {"break", 4, "Bb7 | Bb7 | F7 | F7", {
        [U_TU]  = "m:l16 v104 q6 o1 b-8. b- r8 o2 d8 f8 a- f d8 c8 | o1 b-8. b- r8 o2 d8 f8 a- b- a- f d c |"
                  " o1 f8. f r8 a8 o2 c8 e- f e- c o1 a8 | o1 f8 a8 o2 c8 e-8 f8 e-8 c8 o1 a8 |",
        [U_TP]  = "p:v96 @8 X.......|X.......|X.......|X.X.X.X.",
        [U_TB]  = "p:v90 @8 X.......|X.......|X.......|X.X.X.X.",
        [U_DR]  = "d:@16 k:x............... s:........o.o.o.o. !s:o.o.o.o.x.x.X.X. !k:x.......x.......",
    }},
    {"count", 2, "F7 | F7", {
        [U_TU]  = "m:o1 l8 v96 q6 r2 f r r4 | f r r4 f g a >c< |",
        [U_DR]  = "d:@16 k:........x.......|x.......x....... s:........,.o.,.o.|,.o.x.o.x.xxXXXX j:................|..x...x...x...x.",
    }},
    {"end", 2, "Bb7 | Bb7", {
        [U_TU]  = "m:o1 l8 v106 q5 b- r a- a q8 b-2 | r1 |",
        [U_TP]  = "m:o4 l8 v106 q5 >d< r >c c+< q8 >d2< | r1 |",
        [U_TB]  = "m:o4 l8 v90 q5 (fa-) r (e-g-) (eg) q8 (dgb-)2 | r1 |",
        [U_EP]  = "m:o4 l8 v70 r2 q8 (a->dg<)2 | r1 |",
        [U_DR]  = "d:@16 k:x...x.x.x.......|................ s:X.,,X.X.X.......|................ y:........X.......|................",
    }},
};

static const SongDef s_bumper = {
    "bumper", "Bb", 120.0f, 0, 0.42f, 0.307f, 0.75f, 0.95f, 8, {
        [U_TU] = PL(P_TUBA, 0.95f, 0.0f, 0.04f, 0.0f),
        [U_TP] = PL(P_BRASS, 0.68f, 0.14f, 0.14f, 0.06f),
        [U_TB] = PR(P_BRASS, 0.48f, -0.24f, 0.14f, 0.0f, 53, 72),
        [U_EP] = PR(P_EPIANO, 0.46f, 0.30f, 0.12f, 0.0f, 58, 77),
        [U_DR] = P(P_DRUMS, 1.40f, 0.0f, 0.06f, 0.0f),
        [U_EG] = PR(P_EGUITAR, 0.62f, -0.40f, 0.06f, 0.0f, 60, 79),
        [U_TK] = PS(P_DRUMS, 1.05f, -0.15f, 0.06f, 0.0f, 0, 0, "d:@16 w:x..x..x...x.x... T:......x.......x. t:.........x.x.... c:....x.......x..."),
        [U_ORG] = PS(P_ORGAN, 0.44f, 0.22f, 0.12f, 0.0f, 62, 81, "p:v84 @8 x..x.xx.|x.xx.xx."),
    },
    k_bumper, 7, {0, 1, 2, 3, 4, -1}, 1, 0xb0b, .count = 6, .end = 7,
};

// ============================================================ TOSS (g major jazz shuffle, 110 bpm)
enum { S_VIB, S_ORG, S_BS, S_DR, S_BR, S_PAN, S_TK, S_GT };

#define TOSS_A_CHORDS "G^7 Em7 | Am7 D7 | Bm7 E7b9 | Am7 D7 | G^7 G7 | C^7 Cm6 | Bm7 E7b9 | Am7 D7"
#define TOSS_A_MEL "b4 a b >d4< b4 | >c4< b a f+4 a4 | d4 c+ d f4 e4 | e2 r4 d4 |" \
                   " b4 a b >d4 f4< | >e4 d c e-4 c4< | b4 a f+ g+4 f4 | e2 r2 |"
#define TOSS_DRUMS "e:x.xxx.xx p:..x...x. r:......x. k:,...,..."

static const SecDef k_toss[] = {
    {"intro", 2, "Am7 D7 | Am7 D7", {
        [S_ORG] = "p:v74 @8 x..xx..x",
        [S_BS]  = "b:@4 131b",
        [S_DR]  = "d:@8 " TOSS_DRUMS " !s:....x.xX",
    }},
    {"a", 8, TOSS_A_CHORDS, {
        [S_VIB] = "m:o4 l8 v94 q7 " TOSS_A_MEL,
        [S_ORG] = "p:v72 @8 x..xx..x",
        [S_BS]  = "b:@4 131b",
        [S_DR]  = "d:@8 " TOSS_DRUMS " !s:....x.xX",
    }},
    {"a2", 8, TOSS_A_CHORDS, {
        [S_VIB] = "m:o4 l8 v96 q7 " TOSS_A_MEL,
        [S_BR]  = "p:v76 @8 ........|........|........|....X-x.|........|........|........|X..xX.x.",
        [S_ORG] = "p:v70 @8 x..xx..x",
        [S_BS]  = "b:@4 131b",
        [S_DR]  = "d:@8 " TOSS_DRUMS " u:..x...x. !s:....x.xX !y:.......x",
    }},
    {"b", 8, "C^7 | Cm6 F9 | Bm7 | Bb7 | Am7 | D7b9 | G6 Em7 | Am7 D7", {
        [S_PAN] = "m:o5 l8 v90 q7 g2. e4 | e-4. d c4 a4 | b2. f+4 | a-4. g f4 d4 |"
                  " >c4.< b a4 e4 | f+4. e- d4 c4 | b4 a g e4 g4 | a2 f+4 r4 |",
        [S_VIB] = "m:o4 l8 v84 q7 g2. e4 | e-4. d c4 a4 | b2. f+4 | a-4. g f4 d4 |"
                  " >c4.< b a4 e4 | f+4. e- d4 c4 | b4 a g e4 g4 | a2 f+4 r4 |",
        [S_BR]  = "p:v62",
        [S_ORG] = "p:v66 @8 x..xx..x",
        [S_BS]  = "b:@4 135b 131b 135b 135b 1358 135b 131b 131b",
        [S_DR]  = "d:@8 " TOSS_DRUMS " u:..x...x. !s:....x.xX",
    }},
    {"a3", 8, TOSS_A_CHORDS, {
        [S_VIB] = "m:o4 l8 v96 q7 " TOSS_A_MEL,
        [S_PAN] = "m:o5 l8 v74 q7 " TOSS_A_MEL,
        [S_BR]  = "p:v80 @8 X..x....|........|X..x....|....X-x.|X..x....|........|X..x....|X..xX.x.",
        [S_ORG] = "p:v72 @8 x..xx..x",
        [S_BS]  = "b:@4 131b",
        [S_DR]  = "d:@8 ^y:X " TOSS_DRUMS " u:..x...x. !s:...xx.xX",
    }},
    {"count", 2, "D7 | D7", {
        [S_BS]  = "m:o2 l4 v98 q7 r2 d r | d e f f+ |",
        [S_ORG] = "p:v66 @8 ........|......xx",
        [S_DR]  = "d:@8 p:......x.|..x...x. e:....x.xx|x.xxx.xx r:....x...|x...x... s:........|.....xxX",
    }},
    {"end", 2, "D7 | G69", {
        [S_BR]  = "m:o4 l8 v96 q5 (f+a>ce<) r r4 q8 (a>de<)2 | r1 |",
        [S_VIB] = "m:o4 l8 v104 q7 r4 a b q8 >d2< | r1 |",
        [S_PAN] = "m:o5 l8 v70 q7 r4 a b q8 >d2< | r1 |",
        [S_ORG] = "m:o4 l8 v72 q5 (f+>c<) r r4 q8 (b>e<)2 | r1 |",
        [S_BS]  = "m:o2 l8 v104 q7 d4 e f+ q8 g2 | r1 |",
        [S_DR]  = "d:@8 k:x...x...|........ s:X...X...|........ e:..xx....|........ y:....X...|........",
    }},
};

static const SongDef s_toss = {
    "toss", "G", 110.0f, 1.0f, 0, 0.257f, 0.75f, 1.05f, 8, {
        [S_VIB] = PL(P_VIBES, 0.76f, 0.14f, 0.18f, 0.10f),
        [S_ORG] = PR(P_ORGAN, 0.50f, -0.28f, 0.12f, 0.0f, 55, 74),
        [S_BS]  = PR(P_FINGERBASS, 0.90f, 0.0f, 0.02f, 0.0f, 31, 0),
        [S_DR]  = P(P_DRUMS, 1.90f, 0.0f, 0.08f, 0.0f),
        [S_BR]  = PR(P_BRASS, 0.40f, 0.30f, 0.18f, 0.0f, 57, 74),
        [S_PAN] = PL(P_STEELPAN, 0.56f, -0.10f, 0.20f, 0.12f),
        [S_TK]  = PS(P_DRUMS, 1.35f, 0.20f, 0.08f, 0.0f, 0, 0, "d:@8 c:..x...x. Q:x..x.... q:.....x.x j:.x.x.x.x"),
        [S_GT]  = PS(P_GUITAR, 0.62f, -0.38f, 0.08f, 0.0f, 52, 71, "s:v92 @8 D.d.D.d."),
    },
    k_toss, 7, {0, 1, 2, 3, 4, -1}, 1, 0x7055, .count = 6, .end = 7,
};

// ============================================================ GLIDE (d major lydian fusion, 105 bpm)
enum { G_LD, G_FL, G_NY, G_PAD, G_STR, G_BS, G_DR, G_BEL, G_EP, G_TK, G_SPC };

#define GLIDE_A_CHORDS "D^9 | E/D | Bm9 | G^9 | D^9 | E/D | G^9 | A9sus4 A13"
#define GLIDE_A_MEL "a2. f+4 | g+2. b4 | >c+2 d4< b4 | a2. r4 | f+4. a >d2< | >e2 d4< b4 | >d4. c+< b4 a4 | b2 >c+2< |"
#define GLIDE_ARP "a:v66 @16 0213 4213 0213 4231"
#define GLIDE_DRUMS "k:x.....x...x..... r:....x.......x... h:o,o,o,o,o,o,o,o, z:,,o,,,o,,,o,,,o,"

static const SecDef k_glide[] = {
    {"intro", 4, "D^9 | E/D | D^9 | E/D", {
        [G_NY]  = GLIDE_ARP,
        [G_PAD] = "p:v66",
        [G_BS]  = "b:v70 @8 1------- 1------- 1------- 1-----b-",
        [G_BEL] = "m:o6 l8 v52 r2 a >c+ e f+< | r1 | r2 a b >e g+< | r1 |",
        [G_DR]  = "d:@16 h:................|................|o,o,o,o,o,o,o,o,|o,o,o,o,o,o,o,o, !q:........o..o.x..",
    }},
    {"a", 8, GLIDE_A_CHORDS, {
        [G_LD]  = "m:o5 l8 v96 q8 " GLIDE_A_MEL,
        [G_NY]  = GLIDE_ARP,
        [G_PAD] = "p:v58",
        [G_EP]  = "p:v46",
        [G_BS]  = "b:@8 1---5-8-",
        [G_DR]  = "d:@16 " GLIDE_DRUMS,
    }},
    {"b", 8, "G^9 | A/G | F#m7 | Bm9 | Em9 | F#m7 | G^9 | A9sus4", {
        [G_LD]  = "m:o5 l8 v98 q8 >d2.< b4 | >c+2. e4< | >c+4.< a f+2 | b2. >c+4< | >d2< b4 g4 | a2 f+4 e4 | f+2 a4 b4 | b1 |",
        [G_FL]  = "m:o5 l8 v74 q8 b2. g4 | a2. >c+4< | a4. f+ c+2 | f+2. a4 | b2 g4 e4 | f+2 e4 c+4 | d2 f+4 g4 | e1 |",
        [G_NY]  = GLIDE_ARP,
        [G_STR] = "p:v62",
        [G_PAD] = "p:v50",
        [G_BS]  = "b:@8 1---5-3-",
        [G_DR]  = "d:@16 " GLIDE_DRUMS " Q:......o.......o. !t:........x.x..... !T:............x.x.",
    }},
    {"c", 8, "F^9 | G/F | Em7 A7 | D^9 | Bb^9 | C/Bb | Em7 A7sus4 | A13", {
        [G_LD]  = "m:o5 l8 v104 q8 >c2.< a4 | >d2.< b4 | >e2 c+2< | >d1< | >d2. c4< | >e2. d4< | >e2 d2< | >c+2< a2 |",
        [G_FL]  = "m:o4 l8 v80 q8 >c2.< a4 | >d2.< b4 | >e2 c+2< | >d1< | >d2. c4< | >e2. d4< | >e2 d2< | >c+2< a2 |",
        [G_NY]  = GLIDE_ARP,
        [G_STR] = "p:v72",
        [G_PAD] = "p:v54",
        [G_BS]  = "b:@8 1.1.5.8b",
        [G_DR]  = "d:@16 ^y:X k:x.....x...x..... s:....X.......X... h:x,o,x,o,x,o,x,o, j:..x...x...x...x. !t:x.x.x.x......... !T:........x.x.x.x.",
        [G_BEL] = "m:o6 l8 v48 r2 c e g a | r1 | r1 | r1 | r2 d f a >c< | r1 | r1 | r1 |",
    }},
    {"a2", 8, GLIDE_A_CHORDS, {
        [G_LD]  = "m:o5 l8 v102 q8 " GLIDE_A_MEL,
        [G_FL]  = "m:o4 l8 v80 q8 " GLIDE_A_MEL,
        [G_NY]  = GLIDE_ARP,
        [G_PAD] = "p:v54",
        [G_STR] = "p:v56",
        [G_EP]  = "p:v46",
        [G_BS]  = "b:@8 1.1.5.8b",
        [G_DR]  = "d:@16 ^y:X k:x.....x...x..... s:....X.......X... h:x,o,x,o,x,o,x,o, z:,,o,,,o,,,o,,,o,",
    }},
    {"count", 2, "A9sus4 | A9sus4 A13", {
        [G_PAD] = "p:v66 @8 ....X---|----X---",
        [G_STR] = "p:v64 @8 ........|X-------",
        [G_NY]  = "a:v66 @16 ................|0213421302134213",
        [G_BS]  = "m:o1 l2 v88 q8 r2 a2 | a1 |",
        [G_BEL] = "m:o5 l8 v44 r1 | a b >d v50 e v56 f+ g v62 b >c+< |",
        [G_DR]  = "d:@16 h:........o,o,o,o,|o,o,o,o,x,x,x,x, r:........x.......|x.......x....... q:................|..........o.xxxx",
    }},
    {"end", 2, "A9sus4 D^9 | D^9", {
        [G_LD]  = "m:o5 l8 v104 q8 e4 f+ g+ a2 | r1 |",
        [G_FL]  = "m:o4 l8 v84 q8 e4 f+ g+ a2 | r1 |",
        [G_STR] = "p:v78",
        [G_PAD] = "p:v60",
        [G_BS]  = "m:o1 l2 v92 q8 a d | ^1 |",
        [G_BEL] = "m:o5 l16 v58 r2 a b >d e f+ a b >d< | r1 |",
        [G_DR]  = "d:@16 k:x.......x.......|................ q:....o.o.........|................ y:........o.......|................",
    }},
};

static const SongDef s_glide = {
    "glide", "D", 105.0f, 0, 0.06f, 0.200f, 0.75f, 1.35f, 11, {
        [G_LD]  = PM(P_LEAD, 0.60f, 0.0f, 0.30f, 0.22f, 0.07f),
        [G_FL]  = PM(P_FLUTE, 0.50f, -0.20f, 0.30f, 0.16f, 0.05f),
        [G_NY]  = PR(P_NYLON, 0.95f, 0.34f, 0.18f, 0.12f, 59, 79),
        [G_PAD] = PR(P_PAD, 0.30f, 0.0f, 0.46f, 0.0f, 55, 79),
        [G_STR] = PR(P_STRINGS, 0.30f, -0.10f, 0.46f, 0.0f, 60, 84),
        [G_BS]  = PR(P_FINGERBASS, 0.86f, 0.0f, 0.03f, 0.0f, 26, 0),
        [G_DR]  = P(P_DRUMS, 1.20f, 0.0f, 0.10f, 0.0f),
        [G_BEL] = PL(P_BELL, 0.28f, 0.34f, 0.40f, 0.24f),
        [G_EP]  = PR(P_EPIANO, 0.50f, -0.30f, 0.22f, 0.0f, 55, 76),
        [G_TK]  = PS(P_DRUMS, 1.10f, 0.0f, 0.12f, 0.0f, 0, 0, "d:@16 T:x.....x...x..... t:........x.....x. j:..x...x...x...x. c:....x.......x..."),
        [G_SPC] = PS(P_STRINGS, 0.70f, 0.16f, 0.34f, 0.0f, 62, 79, "a:v90 @8 02012031"),
    },
    k_glide, 7, {0, 1, 2, 3, 4, -1}, 1, 0x611de, .count = 6, .end = 7,
};

// ============================================================ RESULTS (f major, 116 bpm)
enum { R_BR, R_EP, R_GT, R_BS, R_DR, R_BEL, R_LD };

static const SecDef k_results[] = {
    {"pickup", 1, "C7sus4 C7", {
        [R_DR] = "d:@16 k:x.......x....... t:........x.x..... T:............x.x. y:X...............",
        [R_BS] = "b:@8 1...1.b.",
        [R_EP] = "p:v66 @8 X...X...",
    }},
    {"loop", 8, "Bb^9 | C9sus4 C7 | Am7 D7b9 | Gm9 C13 | Bb^9 | C9sus4 C7 | Am7 Dm9 | Gm7 C7", {
        [R_BR]  = "m:o5 l8 v104 q7 r c f g a4 >c< a | g4 f4 e2 | e4 a4 f+4 a4 | b-4 a4 g4 e4 |"
                  " r c f g a4 >c d< | >c4< a4 g2 | a4 g4 f4 e4 | f2 e2 |",
        [R_LD]  = "m:o5 l8 v84 q7 r c f g a4 >c< a | g4 f4 e2 | e4 a4 f+4 a4 | b-4 a4 g4 e4 |"
                  " r c f g a4 >c d< | >c4< a4 g2 | a4 g4 f4 e4 | f2 e2 |",
        [R_EP]  = "p:v64 @8 X-.X----",
        [R_GT]  = "s:v88 @8 D.du.udu",
        [R_BS]  = "b:@16 1..1..8.5..1.5.b",
        [R_DR]  = "d:@16 ^y:X k:x.....x.x.....x. s:....X..,.,..X.., c:....x.......x... h:x,o,x,o,x,o,x,o, !H:..............x.",
        [R_BEL] = "m:o6 l8 v50 r2 r f a >c< | r1 | r1 | r1 | r2 r f a >d< | r1 | r1 | r1 |",
    }},
    {"b", 8, "Dm9 | G13 | C^9 | Am7 | Bb^9 | C/Bb | Am7 D7b9 | Gm9 C9sus4", {
        [R_LD]  = "m:o5 l8 v104 q7 r a >c d f4 e d< | >e4. d< b4 g4 | r g b >d e4 d< b | a2. r4 |"
                  " r f a >c d4 c< a | g4. a >c4 e4< | e4 g4 f+4 a4 | b-4. a g4 f4 |",
        [R_BR]  = "p:v78 @8 ......X.|....x.X.|......X.|........|......X.|....x.X.|........|X...X.x.",
        [R_EP]  = "p:v68 @8 X-.X----",
        [R_GT]  = "s:v72 @16 d-x.x-u-d-x.x-u-",
        [R_BS]  = "b:@16 1..1..8.5..1.5.b",
        [R_DR]  = "d:@16 k:x.....x.x....... s:....X..,.,..X..o e:x.x.x.x.x.x.x.x. !t:........x.x..... !T:............x.x.",
        [R_BEL] = "m:o6 l8 v46 r1 | r1 | r1 | r2 r c e g | r1 | r1 | r1 | r1 |",
    }},
};

static const SongDef s_results = {
    "results", "F", 116.0f, 0, 0.10f, 0.299f, 0.75f, 1.0f, 7, {
        [R_BR]  = PL(P_BRASS, 0.66f, 0.0f, 0.16f, 0.08f),
        [R_EP]  = PR(P_EPIANO, 0.50f, -0.30f, 0.16f, 0.0f, 55, 76),
        [R_GT]  = PR(P_GUITAR, 0.56f, 0.36f, 0.10f, 0.0f, 52, 74),
        [R_BS]  = PR(P_FINGERBASS, 0.90f, 0.0f, 0.02f, 0.0f, 29, 0),
        [R_DR]  = P(P_DRUMS, 1.45f, 0.0f, 0.06f, 0.0f),
        [R_BEL] = PL(P_BELL, 0.28f, 0.30f, 0.32f, 0.20f),
        [R_LD]  = PM(P_LEAD, 0.34f, 0.18f, 0.18f, 0.14f, 0.03f),
    },
    k_results, 3, {0, 1, 2, -1}, 1, 0x5e5,
};

// ============================================================ FINALE (bb major, 96 bpm)
enum { F_BR, F_BR2, F_STR, F_TI, F_DR, F_BEL, F_BS, F_GT, F_LD };

#define FIN_CHORDS "Bb^9 | Gm9 | Cm9 | F9sus4 F7 | Eb^9 | Dm7 G7b9 | Cm9 F13 | Bb^9 . Cm7 F7"
#define FIN_DRUMS "k:x...x...x...x... s:....X.......X... h:x.o.x.o.x.o.x.o."

static const SecDef k_finale[] = {
    {"intro", 2, "Eb^9 | F9sus4 F7", {
        [F_BR]  = "m:o4 l4 v100 q7 f b- >d f< | >e-2. r4< |",
        [F_BR2] = "p:v90 @8 X-------|X---X---",
        [F_STR] = "p:v70",
        [F_TI]  = "m:o2 l16 v64 r1 | v50 f f f f v60 f f f f v74 f f f f v92 f f f f |",
        [F_DR]  = "d:@16 ^y:X !s:o.o.o.o.x.x.X.X.",
        [F_BS]  = "b:@8 1------- 1---1---",
    }},
    {"a", 8, FIN_CHORDS, {
        [F_BR]  = "m:o5 l8 v104 q7 k-7 " THEME7 " f2. r4 |",
        [F_BR2] = "p:v84 @8 X---x.x.",
        [F_STR] = "p:v66",
        [F_TI]  = "m:o2 l4 v88 b-2 r2 | g2 r2 | c2 r2 | f2 f2 | e-2 r2 | d2 g2 | c2 f2 | b-2 f2 |",
        [F_GT]  = "s:v84 @8 D.du.udu",
        [F_BS]  = "b:@8 1.1.5.8.",
        [F_DR]  = "d:@16 ^y:X " FIN_DRUMS " !s:....X.......o.xx",
        [F_BEL] = "m:o6 l8 v50 r2 r d f b- | r1 | r1 | r1 | r2 r e- g b- | r1 | r1 | r1 |",
    }},
    {"b", 4, "Gm9 | Eb^9 | Cm9 | F9sus4 F7", {
        [F_STR] = "m:o5 l4 v92 q8 d2. c | b-2. a | g2 b-2 | >c2< a2 |",
        [F_BR2] = "p:v70",
        [F_TI]  = "m:o2 l4 v72 g1 | e-1 | c1 | v54 f16 f16 f16 f16 v62 f16 f16 f16 f16 v74 f16 f16 f16 f16 v90 f16 f16 f16 f16 |",
        [F_BS]  = "b:@8 1---5---",
        [F_DR]  = "d:@16 k:x.......x....... h:x.o.x.o.x.o.x.o. !s:o.o.o.o.x.x.X.X.",
        [F_GT]  = "s:v70 @8 d...d...",
    }},
    {"a2", 8, FIN_CHORDS, {
        [F_BR]  = "m:o5 l8 v108 q7 k-7 " THEME7 " f2. r4 |",
        [F_LD]  = "m:o6 l8 v84 q7 k-7 " THEME7 " f2. r4 |",
        [F_STR] = "m:o4 l2 v76 q8 d1 | d1 | e-2 g2 | b-2 a2 | g1 | f2 f2 | e-2 e-2 | d2 e-2 |",
        [F_BR2] = "p:v88 @8 X---x.x.",
        [F_TI]  = "m:o2 l4 v92 b-2 r2 | g2 r2 | c2 r2 | f2 f2 | e-2 r2 | d2 g2 | c2 f2 | b-2 f2 |",
        [F_GT]  = "s:v88 @8 D.du.udu",
        [F_BS]  = "b:@8 1.1.5.8.",
        [F_DR]  = "d:@16 ^y:X " FIN_DRUMS " j:..x...x...x...x. !s:....X.......o.xx",
        [F_BEL] = "m:o6 l8 v50 r2 r d f b- | r1 | r1 | r1 | r2 r e- g b- | r1 | r1 | r1 |",
    }},
    {"coda", 2, "Eb^9 F/Eb | Bb^9", {
        [F_BR]  = "m:o4 l8 v100 q8 g2 a2 | b-1 |",
        [F_LD]  = "m:o5 l8 v80 q8 g2 a2 | b-1 |",
        [F_BR2] = "p:v92 @8 X---X---|X-------",
        [F_STR] = "p:v80",
        [F_TI]  = "m:o2 l4 v90 e-2 f2 | v60 b-16 b-16 b-16 b-16 v70 b-16 b-16 b-16 b-16 v80 b-16 b-16 b-16 b-16 v96 b-16 b-16 b-16 b-16 |",
        [F_BS]  = "b:@8 1---1--- 1-------",
        [F_DR]  = "d:@16 ^y:X k:x.......x....... !y:X............... !s:................",
        [F_BEL] = "m:o6 l8 v54 r1 | b- >d f b-< r2 |",
    }},
};

static const SongDef s_finale = {
    "finale", "Bb", 96.0f, 0, 0.06f, 0.266f, 0.75f, 1.25f, 9, {
        [F_BR]  = PL(P_BRASS, 0.72f, 0.06f, 0.20f, 0.06f),
        [F_BR2] = PR(P_BRASS, 0.48f, -0.24f, 0.18f, 0.0f, 55, 74),
        [F_STR] = PR(P_STRINGS, 0.40f, 0.18f, 0.40f, 0.0f, 55, 79),
        [F_TI]  = PL(P_TIMPANI, 1.00f, 0.0f, 0.20f, 0.0f),
        [F_DR]  = P(P_DRUMS, 1.35f, 0.0f, 0.10f, 0.0f),
        [F_BEL] = PL(P_BELL, 0.28f, 0.30f, 0.36f, 0.20f),
        [F_BS]  = PR(P_FINGERBASS, 0.84f, 0.0f, 0.03f, 0.0f, 34, 0),
        [F_GT]  = PR(P_GUITAR, 0.50f, 0.36f, 0.10f, 0.0f, 52, 74),
        [F_LD]  = PM(P_LEAD, 0.36f, -0.08f, 0.22f, 0.14f, 0.03f),
    },
    k_finale, 5, {0, 1, 2, 3, 4, -1}, 1, 0xf1a1e,
};

// ============================================================ SPOT (d minor sneak, 112 bpm)
// tiptoe chromatic climbs over a minor-sixth vamp; the intensity stem adds a ticking clock,
// a heartbeat tom and tense strings for the last seconds of a round
enum { O_VIB, O_FL, O_MAR, O_NY, O_EP, O_BS, O_DR, O_BEL, O_STR, O_TK };

#define SPOT_A_CHORDS "Dm6 | Dm6 | Gm6 | A7b9 | Dm6 | Bb7 | Em7b5 A7b9 | Dm6 A7"
#define SPOT_MEL "o4 r4 a r b r o5 c+ d | f4 e d c+ d r4 | r4 d r e r f+ g | b-4 a g e4 c+4 |" \
                 " o4 r4 a r b r o5 c+ d | a-4 g f d4 r4 | g4 e b- a4 g e | d4 r o4 a o5 c+4 e4 |"
#define SPOT_DRUMS "k:x.......x.o..... n:....x.......x... u:,.o.,.o.,.o.,.o. z:,,o,,,o,,,o,,,o,"
#define SPOT_TICK "d:@16 l:o.,.o.,.o.,.o.,. T:x..o....x..o.... Z:,,,,,,,,,,,,,,,,"

static const SecDef k_spot[] = {
    {"intro", 2, "Dm6 | A7b9", {
        [O_BS]  = "m:o2 l8 v96 q3 d r r a r d r r | a r r e r a r c+ |",
        [O_MAR] = "m:o5 l16 v80 q4 r2 r8 a a r4 | r2 r8 g+ a r4 |",
        [O_DR]  = "d:@16 n:....x.......x... z:,,o,,,o,,,o,,,o, !u:........,.o.x.X.",
        [O_TK]  = SPOT_TICK,
    }},
    {"a", 8, SPOT_A_CHORDS, {
        [O_VIB] = "m:v92 q5 l8 " SPOT_MEL,
        [O_NY]  = "s:v58 @8 .d-..d-.",
        [O_BS]  = "b:@8 1.5.8.5b",
        [O_EP]  = "p:v40 @8 X-......",
        [O_DR]  = "d:@16 ^y:o " SPOT_DRUMS,
        [O_MAR] = "a:v46 @8 ...2...1",
        [O_STR] = "p:v44",
        [O_TK]  = SPOT_TICK,
    }},
    {"a2", 8, SPOT_A_CHORDS, {
        [O_FL]  = "m:v90 q4 l8 k12 " SPOT_MEL,
        [O_VIB] = "a:v50 @8 .2.1.3.2",
        [O_NY]  = "s:v58 @8 .d-..d-.",
        [O_BS]  = "b:@8 1.5.8.5b",
        [O_EP]  = "p:v40 @8 X-......",
        [O_DR]  = "d:@16 " SPOT_DRUMS " r:......o.......o.",
        [O_STR] = "p:v44",
        [O_TK]  = SPOT_TICK,
    }},
    {"b", 8, "F^7 | Bb^7 | Em7b5 | A7b9 | Dm9 | G13 | Gm9 C13 | Em7b5 A7b9", {
        [O_MAR] = "m:v96 q6 l8 o5 c d e g f e c o4 a | o4 b- o5 d f a g f d o4 b- | o5 e g b- o6 d c+ o5 b- g e |"
                  " o5 a g e c+ o4 b- o5 c+ e g | o5 a4. f e4 d4 | o5 b4 d f e4 r4 | o5 b- a g f e g b- o6 d |"
                  " o6 d4 o5 b- g e4 c+4 |",
        [O_VIB] = "m:v58 q8 l2 o4 a e | f a | g b- | a g | a f | g f | f e | e c+ |",
        [O_NY]  = "s:v54 @8 d-.u-.d-",
        [O_BS]  = "b:@4 135b",
        [O_EP]  = "p:v42 @8 ..X-..x-",
        [O_DR]  = "d:@16 k:x.......x....... u:,.o.,.o.,.o.,.o. n:....x.......x... e:x..x..x.x..x..x.",
        [O_STR] = "p:v52",
        [O_BEL] = "m:o5 l16 v52 r1 | r1 | r1 | r1 | r2 a >d f a< r4 | r1 | r1 | r1 |",
        [O_TK]  = SPOT_TICK,
    }},
    {"break", 4, "Dm6 | Dm6 | A7b9 | A7b9", {
        [O_BS]  = "m:o2 l8 v100 q3 d r r r r r d r | d r r r r r d r | a r r r r r a r | a r e r a r o3 c+ r |",
        [O_VIB] = "m:v86 q4 l8 o4 r4 a r b r o5 c+ d | r1 | o4 r4 e r f r g a | r1 |",
        [O_MAR] = "m:o5 l16 v78 q4 r2 r8 a a r4 | r2 r8 a a r4 | r2 r8 g+ a r4 | r2 r8 g+ a r4 |",
        [O_DR]  = "d:@16 n:....x.......x... k:x.........x..... !s:........o.o.xxXX",
        [O_TK]  = SPOT_TICK,
    }},
    {"end", 2, "Dm6 | Dm6", {
        [O_VIB] = "m:o5 l8 v96 q5 e- d c+ r q8 (fb)2 | r1 |",
        [O_MAR] = "m:o4 l8 v88 q5 e- d c+ r q8 (da)2 | r1 |",
        [O_BS]  = "m:o2 l8 v104 q4 a r a r q7 d2 | r1 |",
        [O_EP]  = "m:o4 l8 v60 r2 q8 (fa>e<)2 | r1 |",
        [O_DR]  = "d:@16 n:....x...........|................ k:x.......x.......|................ i:........o.......|................",
    }},
};

static const SongDef s_spot = {
    "spot", "Dm", 112.0f, 0, 0.30f, 0.335f, 0.75f, 0.9f, 10, {
        [O_VIB] = PL(P_VIBES, 0.70f, 0.15f, 0.22f, 0.10f),
        [O_FL]  = PM(P_FLUTE, 0.52f, -0.15f, 0.22f, 0.12f, 0.02f),
        [O_MAR] = PR(P_MARIMBA, 0.60f, -0.22f, 0.12f, 0.04f, 60, 84),
        [O_NY]  = PR(P_NYLON, 0.50f, -0.35f, 0.10f, 0.0f, 55, 74),
        [O_EP]  = PR(P_EPIANO, 0.34f, 0.25f, 0.18f, 0.0f, 55, 76),
        [O_BS]  = PR(P_FINGERBASS, 0.85f, 0.0f, 0.02f, 0.0f, 28, 0),
        [O_DR]  = P(P_DRUMS, 1.10f, 0.0f, 0.08f, 0.0f),
        [O_BEL] = PL(P_BELL, 0.26f, 0.30f, 0.36f, 0.22f),
        [O_STR] = PX(P_STRINGS, 0.40f, 0.0f, 0.40f, 0.0f, 57, 79, 1),
        [O_TK]  = PX(P_DRUMS, 1.15f, 0.0f, 0.06f, 0.0f, 0, 0, 1),
    },
    k_spot, 6, {0, 1, 2, 3, 4, -1}, 1, 0x5907, .end = 6,
};

// ============================================================ SKIFF (g minor naval march, 126 bpm)
// a driving tuba ostinato and march snare under a heroic brass tune with a neapolitan turn;
// the flute and marimba trade cheeky answers in the bridge
enum { K_TU, K_BR, K_BL, K_FL, K_MAR, K_STR, K_DR, K_TIM, K_TK, K_SPC };

#define SKIFF_A_CHORDS "Gm | Gm | Eb | D7 | Gm | Cm | Ab D7 | Gm D7"
#define SKIFF_MEL "o4 d4 g4 a b- a g | b-4 a g d4 r4 | e-4 g4 b-4. a | a4 f+4 d4 r4 |" \
                  " d4 g4 a b- o5 c d | e-4 d c o4 g4 r4 | a-4 o5 c4 o4 a4 f+4 | g2 r d f+ a |"
#define SKIFF_DRUMS "k:x.......x.x..... s:..o.x..o.ox.x.oo h:x.x.x.x.x.x.x.x."
#define SKIFF_TIMP "m:o2 l4 v100 g r r r | r1 | e- r r r | d r d r | g r r r | c r r r | a- r d r | g r d r |"

static const SecDef k_skiff[] = {
    {"intro", 2, "Gm | D7", {
        [K_TU]  = "m:o1 l8 v100 q5 g r g r g r g g | a r a r a r f+ a |",
        [K_BL]  = "p:v90 @8 ........|......X.",
        [K_DR]  = "d:@16 s:,.,.,.,.o.o.o.o. !s:o.o.o.o.x.x.X.X. k:x...............",
        [K_TIM] = "m:o2 l4 v96 g r r r | d r d d |",
    }},
    {"a", 8, SKIFF_A_CHORDS, {
        [K_TU]  = "b:v100 @8 11.58.5b",
        [K_BR]  = "m:v100 q7 l8 " SKIFF_MEL,
        [K_BL]  = "p:v70 @8 X...x.x.",
        [K_STR] = "p:v54",
        [K_DR]  = "d:@16 ^y:X " SKIFF_DRUMS,
        [K_TIM] = SKIFF_TIMP,
    }},
    {"b", 8, "Eb | Bb | Cm | D7 | Eb | Bb/D | Cm6 | D7", {
        [K_FL]  = "m:v92 q5 l8 o5 g4 b- g e-4 r4 | f4 d f b-4 r4 | e- f g e- c4 r4 | d e- f+ a o6 c4 o5 a4 |"
                  " b-4 g b- o6 e-4 r4 | o5 b-4 a f d4 r4 | a4 g e- c4 e-4 | f+4 a4 o6 d4 r4 |",
        [K_MAR] = "a:v58 @16 ........0.1.2.1.",
        [K_TU]  = "b:v94 @8 1.5.1.5b",
        [K_BL]  = "p:v84 @8 X...x.x.",
        [K_STR] = "p:v48",
        [K_DR]  = "d:@16 k:x.......x....... s:....x.......x.o. h:x.x.x.x.x.x.x.x. !t:........x.x..... !T:............x.x.",
    }},
    {"a2", 8, SKIFF_A_CHORDS, {
        [K_TU]  = "b:v100 @8 11.58.5b",
        [K_BR]  = "m:v104 q7 l8 " SKIFF_MEL,
        [K_FL]  = "m:v80 q5 l8 k12 " SKIFF_MEL,
        [K_MAR] = "a:v52 @16 0.1.2.3.2.1.0.1.",
        [K_BL]  = "p:v74 @8 X...x.x.",
        [K_STR] = "p:v58",
        [K_DR]  = "d:@16 ^y:X " SKIFF_DRUMS,
        [K_TIM] = SKIFF_TIMP,
    }},
    {"break", 4, "Gm | Gm | D7 | D7", {
        [K_TU]  = "m:o1 l8 v104 q5 g r r r r r r r | g r r r r r r r | a r r r r r r r | a r a r a r a r |",
        [K_BL]  = "p:v96 @8 X.......|X.......|X.......|X.X.X.X.",
        [K_MAR] = "m:o5 l16 v80 q5 d g b- o6 d o5 r4 r2 | r1 | d f+ a o6 d o5 r4 r2 | r1 |",
        [K_DR]  = "d:@16 s:o.o.o.o.o.o.o.o. k:x............... !s:x.x.x.x.xxxxXXXX",
        [K_TIM] = "m:o2 l4 v104 g r r r | g r r r | d r r r | d d d d |",
    }},
    {"count", 2, "D7 | D7", {
        [K_TU]  = "m:o2 l8 v100 q5 r2 d r r4 | d r r4 d c <b- a |",
        [K_TIM] = "m:o2 l8 v96 r2 d4 r4 | d4 r4 d d v104 d d |",
        [K_DR]  = "d:@16 k:........x.......|x.......x....... s:........,.,.,.,.|o.o.o.o.xxxxXXXX",
    }},
    {"end", 2, "Gm | Gm", {
        [K_BR]  = "m:o5 l8 v102 q6 c8. c16 <a f+ q8 g2 | r1 |",
        [K_FL]  = "m:o6 l8 v84 q6 c8. c16 <a f+ q8 g2 | r1 |",
        [K_BL]  = "m:o3 l8 v96 q6 (a->ce-<)8. (a->ce-<)16 (>df+a<) (>df+a<) q8 (g>db-<)2 | r1 |",
        [K_TU]  = "m:o1 l8 v104 q6 a-8. a-16 >d d< q8 g2 | r1 |",
        [K_TIM] = "m:o2 l8 v96 a-8. a-16 d d g2 | r1 |",
        [K_DR]  = "d:@16 k:x..xx.x.x.......|................ s:X..xX.X.X.......|................ y:........X.......|................",
    }},
};

static const SongDef s_skiff = {
    "skiff", "Gm", 126.0f, 0, 0.12f, 0.319f, 0.75f, 0.9f, 10, {
        [K_TU]  = PR(P_TUBA, 0.95f, 0.0f, 0.04f, 0.0f, 31, 0),
        [K_BR]  = PL(P_BRASS, 0.70f, 0.12f, 0.14f, 0.06f),
        [K_BL]  = PR(P_BRASS, 0.50f, -0.22f, 0.12f, 0.0f, 48, 67),
        [K_FL]  = PM(P_FLUTE, 0.50f, -0.15f, 0.20f, 0.10f, 0.02f),
        [K_MAR] = PR(P_MARIMBA, 0.55f, 0.28f, 0.10f, 0.05f, 62, 86),
        [K_STR] = PR(P_STRINGS, 0.30f, 0.0f, 0.40f, 0.0f, 55, 74),
        [K_DR]  = P(P_DRUMS, 1.25f, 0.0f, 0.07f, 0.0f),
        [K_TIM] = P(P_TIMPANI, 0.80f, 0.0f, 0.18f, 0.0f),
        [K_TK]  = PS(P_DRUMS, 1.00f, 0.15f, 0.08f, 0.0f, 0, 0, "d:@16 T:x..x..x.x..x..x. j:..x...x...x...x. c:....x.......x..."),
        [K_SPC] = PS(P_STRINGS, 0.72f, -0.18f, 0.20f, 0.0f, 55, 70, "a:v94 @16 0-000-001-110-00"),
    },
    k_skiff, 7, {0, 1, 2, 3, 4, -1}, 1, 0x5c1ff, .count = 6, .end = 7,
};

// ============================================================ PUCK (d major arcade funk, 140 bpm)
// slap bass and a latin percussion engine under a syncopated lead hook; the steelpan takes the
// bridge and the brass punches every turnaround
enum { Q_SL, Q_LD, Q_PAN, Q_BR, Q_EG, Q_EP, Q_DR, Q_PC, Q_TK, Q_MAR };

#define PUCK_A_CHORDS "D^7 | Bm7 | Em7 | A7 | D^7 | F#7 | Bm7 E9 | Em7 A7"
#define PUCK_HOOK "r o5 a o6 d o5 a o6 e d o5 a f+ | b4 a f+ d4 r4 | r g b o6 d e d o5 b g | a4 g e c+4 e4 |" \
                  " r o5 a o6 d o5 a o6 e d o5 a f+ | a+4 f+ c+ e4 a+4 | b a f+ d e g+ b o6 d | e4 d o5 b a4 c+4 |"
#define PUCK_DRUMS "k:x..x..x...x..x.. s:....X.......X... h:x,o,x,o,x,o,x,o,"
#define PUCK_PERC "d:@16 w:x..x..x...x.x... q:..o...o...o.o... Q:o.......o....... z:,,o,,,o,,,o,,,o,"

static const SecDef k_puck[] = {
    {"intro", 2, "D^7 | A7", {
        [Q_BR]  = "p:v96 @8 X..X..X.|......X.",
        [Q_SL]  = "b:@16 1...............|1...1...5...8.b.",
        [Q_DR]  = "d:@16 k:x..x..x...x..x.. h:x,o,x,o,x,o,x,o, !s:........xxxxXXXX",
        [Q_PC]  = PUCK_PERC,
    }},
    {"a", 8, PUCK_A_CHORDS, {
        [Q_LD]  = "m:v98 q6 l8 " PUCK_HOOK,
        [Q_SL]  = "b:@16 1..18..5.1..8.5b",
        [Q_BR]  = "p:v86 @8 ...X..x.",
        [Q_EG]  = "s:v52 @16 .x.x.x.x.x.x.x.x",
        [Q_EP]  = "p:v42",
        [Q_DR]  = "d:@16 ^y:X " PUCK_DRUMS,
        [Q_PC]  = PUCK_PERC,
    }},
    {"b", 8, "G^7 | F#m7 | Em7 | D^7 | G^7 | F#m7 B7 | Em7 | A7sus4 A7", {
        [Q_PAN] = "m:v100 q6 l8 o5 b4 o6 d4 o5 b a g4 | a4 o6 c+4 o5 a f+ e4 | g4 b4 g f+ e4 | f+4 a4 o6 c+2 |"
                  " o6 d4 o5 b4 a g f+ g | a4 f+ e d+4 f+4 | e4 g b o6 d4 o5 b4 | a4 d4 c+4 e4 |",
        [Q_SL]  = "b:@16 1...5.8.1...5.b.",
        [Q_EP]  = "p:v52 @8 X-..x-..",
        [Q_EG]  = "s:v48 @16 .x.x.x.x.x.x.x.x",
        [Q_DR]  = "d:@16 k:x.......x.x..... s:....X.......X... e:x.x.x.x.x.x.x.x.",
        [Q_PC]  = PUCK_PERC,
    }},
    {"a2", 8, PUCK_A_CHORDS, {
        [Q_LD]  = "m:v100 q6 l8 " PUCK_HOOK,
        [Q_PAN] = "m:v74 q5 l8 k-12 " PUCK_HOOK,
        [Q_SL]  = "b:@16 1..18..5.1..8.5b",
        [Q_BR]  = "p:v92 @8 ...X..x.",
        [Q_EG]  = "s:v54 @16 .x.x.x.x.x.x.x.x",
        [Q_EP]  = "p:v42",
        [Q_DR]  = "d:@16 ^y:X " PUCK_DRUMS " j:..x...x...x...x.",
        [Q_PC]  = PUCK_PERC,
    }},
    {"break", 4, "Em7 | A7 | Em7 | A7", {
        [Q_SL]  = "b:@16 1.1.8.1.5.1.b.1.",
        [Q_BR]  = "p:v96 @8 X.......|....X...|X.......|X.X.X.X.",
        [Q_DR]  = "d:@16 k:x...x...x...x... s:....X.......X... !s:........xxxxXXXX",
        [Q_PC]  = "d:@16 w:x.x.x.x.x.x.x.x. Q:o..o..o.o..o..o.",
    }},
    {"count", 2, "A7 | A7", {
        [Q_SL]  = "m:o1 l8 v100 q5 r2 a r r4 | a r r a a a b >c+< |",
        [Q_DR]  = "d:@16 k:........x.......|x.......x....... s:................|........xxxxXXXX",
        [Q_PC]  = "d:@16 w:........x...x...|x...x...x.x.x.x. z:........,,o,,,o,|,,o,,,o,,,o,,,o,",
    }},
    {"end", 2, "D | D", {
        [Q_LD]  = "m:o5 l16 v106 q6 b r8 >c+ r8 e r8. q8 f+4. | r1 |",
        [Q_PAN] = "m:o5 l16 v96 q6 b r8 >c+ r8 e r8. q8 f+4. | r1 |",
        [Q_BR]  = "m:o4 l16 v104 q5 (b>dg<) r8 (a>c+e<) r8 (a>c+g<) r8. q8 (a>df+<)4. | r1 |",
        [Q_SL]  = "m:o2 l16 v108 q5 g r8 <a r8 a r8. q8 >d4. | r1 |",
        [Q_DR]  = "d:@16 k:x..x..x...x.....|................ s:X..X..X...X.....|................ y:..........X.....|................",
        [Q_PC]  = "d:@16 w:x..x..x...x.....|................",
    }},
};

static const SongDef s_puck = {
    "puck", "D", 140.0f, 0, 0.10f, 0.297f, 0.75f, 0.8f, 10, {
        [Q_SL]  = PR(P_SLAPBASS, 0.85f, 0.0f, 0.02f, 0.0f, 28, 0),
        [Q_LD]  = PL(P_LEAD, 0.52f, 0.10f, 0.16f, 0.12f),
        [Q_PAN] = PL(P_STEELPAN, 0.62f, -0.18f, 0.16f, 0.08f),
        [Q_BR]  = PR(P_BRASS, 0.55f, 0.20f, 0.12f, 0.0f, 55, 74),
        [Q_EG]  = PR(P_EGUITAR, 0.50f, -0.35f, 0.06f, 0.0f, 60, 79),
        [Q_EP]  = PR(P_EPIANO, 0.34f, 0.30f, 0.16f, 0.0f, 55, 76),
        [Q_DR]  = P(P_DRUMS, 1.25f, 0.0f, 0.06f, 0.0f),
        [Q_PC]  = P(P_DRUMS, 0.90f, 0.25f, 0.06f, 0.0f),
        [Q_TK]  = PS(P_DRUMS, 1.05f, -0.20f, 0.06f, 0.0f, 0, 0, "d:@16 c:....x.......x..x H:..x...x...x...x. T:..............xx"),
        [Q_MAR] = PS(P_MARIMBA, 0.58f, -0.30f, 0.12f, 0.06f, 66, 86, "a:v80 @16 0123210121032103"),
    },
    k_puck, 7, {0, 1, 2, 3, 4, -1}, 1, 0x9ec7, .count = 6, .end = 7,
};

// ============================================================ BONFIRE BEAT (night beach drum circle)
// three songs with a real ending. the lead conga line (part BF_LD) is what players hit: it is
// exported as the beat map, so charts follow the music. 4-bar sections, 8-bar phrases, strong ones
enum { BF_LD, BF_PC, BF_BS, BF_GT, BF_FL, BF_MAR, BF_PAD, BF_BR };

#define BEAT_PARTS \
        [BF_LD]  = P(P_DRUMS, 1.35f, 0.0f, 0.10f, 0.0f), \
        [BF_PC]  = P(P_DRUMS, 0.80f, 0.22f, 0.08f, 0.0f), \
        [BF_BS]  = PR(P_FINGERBASS, 0.85f, 0.0f, 0.02f, 0.0f, 28, 0), \
        [BF_GT]  = PR(P_NYLON, 0.55f, -0.30f, 0.12f, 0.0f, 52, 72), \
        [BF_FL]  = PM(P_FLUTE, 0.52f, 0.12f, 0.24f, 0.12f, 0.02f), \
        [BF_MAR] = PR(P_MARIMBA, 0.50f, 0.30f, 0.12f, 0.04f, 60, 84), \
        [BF_PAD] = PR(P_PAD, 0.30f, 0.0f, 0.40f, 0.0f, 52, 76), \
        [BF_BR]  = PR(P_BRASS, 0.50f, -0.15f, 0.12f, 0.0f, 55, 74)

// ---- embers: a dorian, 96 bpm, 32 bars
#define B1_CH "Am7 | D9 | Am7 | D9"
#define B1_GT "s:v60 @8 d...d.u."
#define B1_PC "d:@16 z:,,o,,,o,,,o,,,o, k:x.......x......."
static const SecDef k_beat1[] = {
    {"intro", 4, B1_CH, {[BF_GT] = B1_GT, [BF_BS] = "b:@4 1.5.", [BF_PAD] = "p:v40",
                         [BF_PC] = "d:@16 z:,,o,,,o,,,o,,,o, !r:x...x...x...x..."}},
    {"a1", 4, B1_CH, {[BF_LD] = "d:@16 Q:X.......x.......", [BF_GT] = B1_GT, [BF_BS] = "b:@4 1.5.", [BF_PAD] = "p:v40", [BF_PC] = B1_PC}},
    {"a2", 4, B1_CH, {[BF_LD] = "d:@16 Q:X...x...x...x...", [BF_GT] = B1_GT, [BF_BS] = "b:@4 1.5.", [BF_PAD] = "p:v40", [BF_PC] = B1_PC}},
    {"b1", 4, B1_CH, {[BF_LD] = "d:@16 Q:X.......X....... q:....x.......x...", [BF_GT] = B1_GT, [BF_BS] = "b:@8 1..5.8..",
                      [BF_FL] = "m:o5 l8 v86 q7 e4. d c4 o4 a4 | b4 a g a2 | o5 e4. g a4 g4 | e2 r2 |", [BF_PC] = B1_PC}},
    {"b2", 4, B1_CH, {[BF_LD] = "d:@16 Q:X.......X....... q:....x.x.....x.x.", [BF_GT] = B1_GT, [BF_BS] = "b:@8 1..5.8..",
                      [BF_FL] = "m:o5 l8 v90 q7 e4. d c4 o4 a4 | b4 a g a2 | o5 c4. d e4 g4 | a2 r2 |", [BF_PC] = B1_PC}},
    {"c1", 4, "F^7 | G | Em7 | Am7", {[BF_LD] = "d:@16 Q:X...........x... q:....x...x.......", [BF_MAR] = "a:v56 @8 0.1.2.1.",
                      [BF_BS] = "b:@4 1.5.", [BF_PAD] = "p:v46", [BF_PC] = B1_PC}},
    {"c2", 4, "F^7 | G | Em7 | Am7", {[BF_LD] = "d:@16 Q:X...x...x...x... q:..x...x...x...x.", [BF_MAR] = "a:v60 @8 0.1.2.1.",
                      [BF_BS] = "b:@8 1..5.8..", [BF_GT] = B1_GT, [BF_PAD] = "p:v46", [BF_PC] = B1_PC " !s:........o.o.xxXX"}},
    {"end", 4, "Am7 | D9 | Am7 | Am7", {
        [BF_LD]  = "d:@16 Q:X...x...x...x...|X...x...x...x...|X...x...x...x...|X...............",
        [BF_GT]  = "p:v66 @8 X...X.x.|X...X.x.|X...X.x.|X-------",
        [BF_BS]  = "m:o2 l4 v96 q7 a r e r | d r a r | a r e r | a1 |",
        [BF_FL]  = "m:o5 l8 v84 q7 e4. d c4 o4 a4 | b4 a g a2 | o5 c4. d e4 g4 | a1 |",
        [BF_PAD] = "p:v44",
        [BF_PC]  = "d:@16 z:,,o,,,o,,,o,,,o,|,,o,,,o,,,o,,,o,|,,o,,,o,,,o,,,o,|................ !y:o...............",
    }},
};
static const SongDef s_beat1 = {
    "beat1", "Am", 96.0f, 0, 0, 0.482f, 0.75f, 1.1f, 8, {BEAT_PARTS},
    k_beat1, 8, {0, 1, 2, 3, 4, 5, 6, 7, -1}, -1, 0xbea1, 0, 1 + BF_LD,
};

// ---- tide line: e minor, 120 bpm, 36 bars, clave-born syncopation
#define B2_CH "Em9 | C^7 | Am9 | B7"
#define B2_GT "s:v58 @16 d..d..d...d.u.d.."
#define B2_PC "d:@16 z:,,o,,,o,,,o,,,o, k:x.....x...x....."
#define B2_FL1 "m:o5 l8 v90 q7 b4 a g e4 d e | e2 r4 g a | b4 a g e4 c4 | f+2 d+4 r4 |"
#define B2_FL2 "m:o5 l8 v92 q7 b4 o6 d e d4 o5 b4 | o6 c2 r4 o5 b a | g4 a b o6 c4 o5 a4 | b1 |"
static const SecDef k_beat2[] = {
    {"intro", 4, B2_CH, {[BF_GT] = B2_GT, [BF_BS] = "b:@8 1..1..5.", [BF_PAD] = "p:v40",
                         [BF_PC] = "d:@16 z:,,o,,,o,,,o,,,o, k:x.....x...x..... !r:x...x...x...x..."}},
    {"a1", 4, B2_CH, {[BF_LD] = "d:@16 Q:X..x..x...x.x...", [BF_GT] = B2_GT, [BF_BS] = "b:@8 1..1..5.", [BF_PAD] = "p:v40", [BF_PC] = B2_PC}},
    {"a2", 4, B2_CH, {[BF_LD] = "d:@16 Q:X..x..x...x.x... q:..x.....x.......", [BF_GT] = B2_GT, [BF_BS] = "b:@8 1..1..5.", [BF_PAD] = "p:v40", [BF_PC] = B2_PC}},
    {"b1", 4, "C^7 | D6 | Bm7 | Em9", {[BF_LD] = "d:@16 Q:X.....x.x.....x. q:...x......x.x...", [BF_MAR] = "a:v54 @16 0..1..2.1..0..1.",
                      [BF_BS] = "b:@8 1..1..5.", [BF_GT] = B2_GT, [BF_PC] = B2_PC}},
    {"b2", 4, "C^7 | D6 | Bm7 | Em9", {[BF_LD] = "d:@16 Q:X.....x.x.....x. q:...x.....xx.x...", [BF_MAR] = "a:v58 @16 0..1..2.1..0..1.",
                      [BF_BS] = "b:@8 1..1..5.", [BF_GT] = B2_GT, [BF_PC] = B2_PC}},
    {"c1", 4, B2_CH, {[BF_LD] = "d:@16 Q:X.......x.x..... m:....x.......x..x", [BF_BS] = "b:@4 1...", [BF_PAD] = "p:v48",
                      [BF_PC] = "d:@16 z:,,o,,,o,,,o,,,o,"}},
    {"c2", 4, B2_CH, {[BF_LD] = "d:@16 Q:X..x..x...x.x... m:....x.........x.", [BF_BS] = "b:@8 1..1..5.", [BF_PAD] = "p:v48",
                      [BF_PC] = B2_PC " !s:........o.o.xxXX"}},
    {"d1", 4, B2_CH, {[BF_LD] = "d:@16 Q:X..x..x.x..x..x. q:..x..x....x.....", [BF_FL] = B2_FL1, [BF_GT] = B2_GT,
                      [BF_BS] = "b:@8 1..1..5.", [BF_PC] = B2_PC}},
    {"d2", 4, B2_CH, {[BF_LD] = "d:@16 Q:X..x..x.x..x..x. q:..x..x....x.....", [BF_FL] = B2_FL2, [BF_GT] = B2_GT,
                      [BF_BS] = "b:@8 1..1..5.", [BF_MAR] = "a:v54 @16 0..1..2.1..0..1.", [BF_PC] = B2_PC}},
    {"end", 4, "C^7 | Am9 | B7 | Em9", {
        [BF_LD]  = "d:@16 Q:X..x..x...x.x...|X..x..x...x.x...|X..x..x...x.x...|X...............",
        [BF_FL]  = "m:o5 l8 v88 q7 e2 r4 g a | b4 a g e4 c4 | f+2 d+4 r4 | e1 |",
        [BF_GT]  = "p:v64 @8 X..X..X.|X..X..X.|X..X..X.|X-------",
        [BF_BS]  = "m:o2 l8 v96 q6 c4 r c g4 r g | a4 r a e4 r e | b4 r b f+4 d+4 | e1 |",
        [BF_PAD] = "p:v44",
        [BF_PC]  = "d:@16 z:,,o,,,o,,,o,,,o,|,,o,,,o,,,o,,,o,|,,o,,,o,,,o,,,o,|................ !y:o...............",
    }},
};
static const SongDef s_beat2 = {
    "beat2", "Em", 120.0f, 0, 0, 0.439f, 0.75f, 1.0f, 8, {BEAT_PARTS},
    k_beat2, 10, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, -1}, -1, 0xbea2, 0, 1 + BF_LD,
};

// ---- wildfire: d minor, 140 bpm, 44 bars, brass on the peak
#define B3_CH "Dm7 | Bb^7 | C | A7"
#define B3_GT "s:v60 @16 d.du.ud.d.du.ud."
#define B3_BS "b:@16 1..1..5.8..1..5."
#define B3_PC "d:@16 k:x...x...x...x... z:,o,o,o,o,o,o,o,o"
#define B3_FL1 "m:o5 l8 v94 q6 d4 f a4 g f e | d4 c d4 f4 r | e4 g c4 e4 g | c+2 e4 a4 |"
#define B3_FL2 "m:o5 l8 v96 q6 f4 a o6 d4 c o5 a g | f4 d f4 b-4 r | g4 o6 c4 o5 b- a g e | a2 c+4 e4 |"
static const SecDef k_beat3[] = {
    {"intro", 4, B3_CH, {[BF_GT] = B3_GT, [BF_BS] = B3_BS, [BF_PAD] = "p:v40",
                         [BF_PC] = "d:@16 k:x...x...x...x... z:,o,o,o,o,o,o,o,o !s:........x.x.xxxx"}},
    {"a1", 4, B3_CH, {[BF_LD] = "d:@16 Q:X...x.x.X...x.x.", [BF_GT] = B3_GT, [BF_BS] = B3_BS, [BF_PC] = B3_PC}},
    {"a2", 4, B3_CH, {[BF_LD] = "d:@16 Q:X...x.x.X...x.x. q:..x.......x.....", [BF_GT] = B3_GT, [BF_BS] = B3_BS, [BF_FL] = B3_FL1, [BF_PC] = B3_PC}},
    {"b1", 4, B3_CH, {[BF_LD] = "d:@16 Q:X.x..x..X.x..x.. q:...x..x....x..x.", [BF_GT] = B3_GT, [BF_BS] = B3_BS, [BF_FL] = B3_FL2, [BF_PC] = B3_PC}},
    {"b2", 4, B3_CH, {[BF_LD] = "d:@16 Q:X.x..x..X.x..x.. m:....x.......x...", [BF_GT] = B3_GT, [BF_BS] = B3_BS,
                      [BF_MAR] = "a:v58 @16 0.1.2.3.2.1.0.1.", [BF_PC] = B3_PC}},
    {"c1", 4, "Bb^7 | C | Dm7 | Dm7", {[BF_LD] = "d:@16 Q:X.......X....... m:....x..x....x..x", [BF_BS] = "b:@4 1...", [BF_PAD] = "p:v50",
                      [BF_PC] = "d:@16 z:,o,o,o,o,o,o,o,o"}},
    {"c2", 4, "Bb^7 | C | A7 | A7", {[BF_LD] = "d:@16 Q:X.x.x.x.X.x.x.x. q:.x.x.x.x.x.x.x.x", [BF_BS] = B3_BS, [BF_PAD] = "p:v50",
                      [BF_PC] = B3_PC " !s:x.x.x.x.xxxxXXXX"}},
    {"d1", 4, B3_CH, {[BF_LD] = "d:@16 ^y:X Q:X..xX..xX..xX.x. q:.x...x...x...x..", [BF_FL] = B3_FL1, [BF_GT] = B3_GT, [BF_BS] = B3_BS,
                      [BF_BR] = "p:v88 @8 X..X..X.", [BF_PC] = B3_PC}},
    {"d2", 4, B3_CH, {[BF_LD] = "d:@16 Q:X..xX..xX..xX.x. q:.x...x...x...x..", [BF_FL] = B3_FL2, [BF_GT] = B3_GT, [BF_BS] = B3_BS,
                      [BF_BR] = "p:v88 @8 X..X..X.", [BF_PC] = B3_PC}},
    {"e1", 4, B3_CH, {[BF_LD] = "d:@16 Q:X.xxX.xxX.xxX.x. m:..........x.....", [BF_FL] = B3_FL1, [BF_MAR] = "a:v60 @16 0.1.2.3.2.1.0.1.",
                      [BF_GT] = B3_GT, [BF_BS] = B3_BS, [BF_BR] = "p:v94 @8 X..X..X.", [BF_PC] = B3_PC}},
    {"end", 4, "Dm7 | Bb^7 | A7 | Dm7", {
        [BF_LD]  = "d:@16 Q:X.x..x..X.x..x..|X.x..x..X.x..x..|X.x.x.x.x.x.x.x.|X...............",
        [BF_FL]  = "m:o5 l8 v96 q6 d4 f a4 g f e | d4 c d4 f4 r | e4 c+ e4 g a4 | d1 |",
        [BF_GT]  = "p:v70 @8 X..X..X.|X..X..X.|X.X.X.X.|X-------",
        [BF_BR]  = "p:v96 @8 X..X..X.|X..X..X.|X.X.X.X.|X-------",
        [BF_BS]  = "m:o2 l8 v100 q6 d4 r d a4 r a | b-4 r b- f4 r f | a4 r a o3 c+4 o2 a4 | d1 |",
        [BF_PAD] = "p:v46",
        [BF_PC]  = "d:@16 k:x...x...x...x...|x...x...x...x...|x.x.x.x.x.x.x.x.|x............... !y:X...............",
    }},
};
static const SongDef s_beat3 = {
    "beat3", "Dm", 140.0f, 0, 0, 0.341f, 0.75f, 0.9f, 8, {BEAT_PARTS},
    k_beat3, 11, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, -1}, -1, 0xbea3, 0, 1 + BF_LD,
};

// ============================================================ BOCCE (d major slow bossa, 84 bpm)
// late afternoon on the sand: nylon guitar and brushes under a vibes tune that leans on the
// ninths; the flute takes the bridge, and a conga stem lifts the last end
enum { BC_VIB, BC_FL, BC_NY, BC_EP, BC_BS, BC_DR, BC_STR, BC_BEL, BC_PC };

#define BOCCE_A_CHORDS "D^9 | Bm9 | Em9 | A13 | D^9 | F#m7 B7b9 | Em9 | A9sus4 A7"
#define BOCCE_A_MEL "f+4. e d4 a4 | b4. a f+2 | g4 f+ e d4 e4 | c+2. r4 | f+4. a >d4< c+4 | c+4 a4 b4. a | g4 b4 e4. f+ | e2 r2 |"
#define BOCCE_GTR "s:v66 @16 C..c..c...c..c.."
#define BOCCE_DRUMS "d:@16 u:x,o,x,o,x,o,x,o, r:......x.......x. k:x.........x....."
#define BOCCE_PERC "d:@16 z:,,o,,,o,,,o,,,o, q:......o.......o. Q:o.........o....."

static const SecDef k_bocce[] = {
    {"intro", 4, "D^9 | Bm9 | Em9 | A9sus4 A7", {
        [BC_NY]  = BOCCE_GTR,
        [BC_BS]  = "b:v70 @8 1--51--5",
        [BC_STR] = "p:v40",
        [BC_DR]  = "d:@16 u:x,o,x,o,x,o,x,o,",
        [BC_BEL] = "m:o6 l8 v46 r2 f+ a >c+ e< | r1 | r1 | r1 |",
    }},
    {"a", 8, BOCCE_A_CHORDS, {
        [BC_VIB] = "m:o5 l8 v88 q7 " BOCCE_A_MEL,
        [BC_NY]  = BOCCE_GTR,
        [BC_EP]  = "p:v42",
        [BC_BS]  = "b:@8 1--51--5",
        [BC_DR]  = BOCCE_DRUMS,
        [BC_PC]  = BOCCE_PERC,
    }},
    {"b", 8, "G^9 | F#m7 | Em9 | D^9 | G^9 | C#m7b5 F#7 | Bm9 E9 | Em9 A7", {
        [BC_FL]  = "m:o5 l8 v86 q8 b2 a4 g4 | a2. e4 | g4. f+ e4 d4 | f+1 | b4 >d4 e4. d< | c+4 e4 a+4. g | f+2 g+4 f+4 | e2 c+2 |",
        [BC_STR] = "p:v52",
        [BC_NY]  = BOCCE_GTR,
        [BC_BS]  = "b:@8 1--51--5",
        [BC_DR]  = BOCCE_DRUMS " e:x...x...x...x...",
        [BC_BEL] = "m:o6 l8 v40 r1 | r1 | r1 | r2 r d f+ a | r1 | r1 | r1 | r1 |",
        [BC_PC]  = BOCCE_PERC,
    }},
    {"a2", 8, BOCCE_A_CHORDS, {
        [BC_VIB] = "m:o5 l8 v90 q7 " BOCCE_A_MEL,
        [BC_FL]  = "m:o4 l8 v70 q8 " BOCCE_A_MEL,
        [BC_NY]  = BOCCE_GTR,
        [BC_EP]  = "p:v40",
        [BC_STR] = "p:v40",
        [BC_BS]  = "b:@8 1--51--5",
        [BC_DR]  = BOCCE_DRUMS,
        [BC_PC]  = BOCCE_PERC,
    }},
    {"end", 2, "Em9 A13 D69 D69 | D69", {
        [BC_VIB] = "m:o5 l8 v96 q8 b a c+ e f+2 | r1 |",
        [BC_FL]  = "m:o4 l8 v72 q8 b a c+ e f+2 | r1 |",
        [BC_NY]  = "s:v78 @16 C...C...C.......|................",
        [BC_STR] = "p:v50",
        [BC_BS]  = "m:o2 l4 v92 q8 e <a >d2 | ^1 |",
        [BC_BEL] = "m:o5 l16 v48 r2 r8 a >d e f+ a8 | r1 |",
        [BC_DR]  = "d:@16 u:x,o,x,o,x.......|................ k:x...x...x.......|................",
    }},
};

static const SongDef s_bocce = {
    "bocce", "D", 84.0f, 0, 0.12f, 0.321f, 0.75f, 1.1f, 9, {
        [BC_VIB] = PL(P_VIBES, 0.70f, 0.12f, 0.24f, 0.14f),
        [BC_FL]  = PM(P_FLUTE, 0.50f, -0.14f, 0.26f, 0.14f, 0.03f),
        [BC_NY]  = PR(P_NYLON, 0.60f, -0.30f, 0.12f, 0.0f, 52, 72),
        [BC_EP]  = PR(P_EPIANO, 0.36f, 0.22f, 0.20f, 0.0f, 55, 76),
        [BC_BS]  = PR(P_FINGERBASS, 0.80f, 0.0f, 0.02f, 0.0f, 28, 0),
        [BC_DR]  = P(P_DRUMS, 1.00f, 0.0f, 0.08f, 0.0f),
        [BC_STR] = PR(P_STRINGS, 0.30f, 0.0f, 0.42f, 0.0f, 57, 79),
        [BC_BEL] = PL(P_BELL, 0.24f, 0.30f, 0.36f, 0.22f),
        [BC_PC]  = PX(P_DRUMS, 0.85f, 0.20f, 0.08f, 0.0f, 0, 0, 1),
    },
    k_bocce, 5, {0, 1, 2, 3, -1}, 1, 0xb0cce, 1, .end = 5,
};

// ============================================================ RAPIDS (a major river run, 132 bpm)
// driving eighth-note bass and muted guitar under a soaring lead; the steelpan sings the bridge.
// the intensity stem (toms, shaker, brass punches, a second drum kit) rises with raft speed and the
// calm-only pad falls away, so the music surges in a rapid and settles in a pool
enum { RV_BS, RV_GT, RV_LD, RV_PAN, RV_PAD, RV_DR, RV_DX, RV_BR };

#define RAPIDS_A_CHORDS "A | C#m7 | D^7 | E7sus4 E | F#m7 | D | Bm7 | E7"
#define RAPIDS_LEAD "o5 e4 a b o6 c+4 o5 b a | g+4 e4 c+4 e4 | f+ a f+ e d4 c+ d | e2 r4 e d |" \
                    " c+4 f+ a o6 c+4 o5 b a | f+4 a4 f+ e d4 | d4 f+ a o6 d4 c+ o5 b | g+2 b4 o6 d4 |"
#define RAPIDS_DRUMS "k:x.....x.x...x... s:....X.......X... h:x,o,x,o,x,o,x,o,"
#define RAPIDS_DRIVE "d:@16 t:..............x. T:...............x z:,o,o,o,o,o,o,o,o j:..x...x...x...x."

static const SecDef k_rapids[] = {
    {"intro", 2, "A | E", {
        [RV_BS] = "b:@8 1.1.1.1.|1.1.5.8.",
        [RV_GT] = "s:v46 @16 x.x.x.x.x.x.x.x.",
        [RV_PAD] = "p:v44",
        [RV_DR] = "d:@16 k:x...x...x...x... h:,.o.,.o.,.o.,.o. !s:........x.x.xxXX",
        [RV_DX] = "d:@16 z:,o,o,o,o,o,o,o,o",
    }},
    {"a", 8, RAPIDS_A_CHORDS, {
        [RV_BS] = "b:@8 11.15.8b",
        [RV_GT] = "s:v50 @16 x.x.x.x.x.x.x.x.",
        [RV_LD] = "m:v96 q7 l8 " RAPIDS_LEAD,
        [RV_PAD] = "p:v42",
        [RV_DR] = "d:@16 ^y:X " RAPIDS_DRUMS,
        [RV_DX] = RAPIDS_DRIVE,
        [RV_BR] = "p:v84 @8 X..X..X.",
    }},
    {"b", 8, "D^7 | E | C#m7 | F#m7 | Bm7 | E | A/C# D | E7sus4 E7", {
        [RV_PAN] = "m:v100 q6 l8 o5 a4. f+ e4 d4 | e4. g+ b4 e4 | g+4. e c+4 e4 | a2 r4 c+ e |"
                   " f+4. d f+4 a4 | g+4. b o6 e4 o5 b4 | a4 g+ a f+4 a4 | b2 g+4 e4 |",
        [RV_BS] = "b:@8 1.15.858",
        [RV_GT] = "s:v46 @8 d.dud.du",
        [RV_PAD] = "p:v50",
        [RV_DR] = "d:@16 k:x.......x.x..... s:....X.......X... e:x.x.x.x.x.x.x.x.",
        [RV_DX] = RAPIDS_DRIVE,
        [RV_BR] = "p:v80 @8 X.......|....X...",
    }},
    {"a2", 8, RAPIDS_A_CHORDS, {
        [RV_BS] = "b:@8 11.15.8b",
        [RV_GT] = "s:v54 @16 x.x.x.x.x.x.x.x.",
        [RV_LD] = "m:v100 q7 l8 " RAPIDS_LEAD,
        [RV_PAN] = "m:v70 q5 l8 k-12 " RAPIDS_LEAD,
        [RV_DR] = "d:@16 ^y:X " RAPIDS_DRUMS,
        [RV_DX] = RAPIDS_DRIVE " c:....x.......x...",
        [RV_BR] = "p:v90 @8 X..X..X.",
    }},
    {"break", 4, "F#m7 | D | E | E", {
        [RV_BS] = "b:@8 1-------|1-------|1.1.1.1.|1111bbbb",
        [RV_PAD] = "p:v52",
        [RV_DR] = "d:@16 k:x.......x....... h:x.x.x.x.x.x.x.x. !s:x.x.x.x.xxxxXXXX",
        [RV_DX] = "d:@16 T:x...x...x...x... !t:........x.x.x.x.",
        [RV_BR] = "p:v92 @8 X.......|X.......|X..X..X.|X.X.X.X.",
    }},
    {"count", 2, "E7sus4 | E7", {
        [RV_BS] = "m:o1 l8 v98 q6 r2 e r r4 | e r e r e e f+ g+ |",
        [RV_GT] = "s:v46 @16 ................|x.x.x.x.x.x.x.x.",
        [RV_DR] = "d:@16 k:........x.......|x.......x....... h:........x,x,x,x,|x,x,x,x,x,x,x,x, t:................|....x.x......... T:................|........x.x..... s:................|............XXXX",
    }},
    {"end", 2, "A | A", {
        [RV_LD]  = "m:o5 l8 v98 q7 f+ a g+ b q8 >c+2< | r1 |",
        [RV_PAN] = "m:o4 l8 v84 q7 f+ a g+ b q8 >c+2< | r1 |",
        [RV_BR]  = "m:o4 l8 v92 q5 (f+a>d<) r (eg+b) (eg+>d<) q8 (ea>c+<)2 | r1 |",
        [RV_BS]  = "m:o2 l8 v104 q6 d d <e e q8 a2 | r1 |",
        [RV_DR]  = "d:@16 k:x...x.x.x.......|................ s:X...X.X.X.......|................ y:........X.......|................",
        [RV_DX]  = "d:@16 T:x.x.x.x.........|................",
    }},
};

static const SongDef s_rapids = {
    "rapids", "A", 132.0f, 0, 0.06f, 0.330f, 0.75f, 0.8f, 8, {
        [RV_BS]  = PR(P_FINGERBASS, 0.85f, 0.0f, 0.02f, 0.0f, 28, 0),
        [RV_GT]  = PR(P_EGUITAR, 0.46f, -0.32f, 0.06f, 0.0f, 57, 76),
        [RV_LD]  = PL(P_LEAD, 0.50f, 0.10f, 0.16f, 0.12f),
        [RV_PAN] = PL(P_STEELPAN, 0.60f, -0.16f, 0.16f, 0.08f),
        [RV_PAD] = PX(P_STRINGS, 0.34f, 0.0f, 0.40f, 0.0f, 55, 76, 2),
        [RV_DR]  = P(P_DRUMS, 1.20f, 0.0f, 0.06f, 0.0f),
        [RV_DX]  = PX(P_DRUMS, 0.95f, 0.2f, 0.06f, 0.0f, 0, 0, 1),
        [RV_BR]  = PX(P_BRASS, 0.52f, 0.22f, 0.12f, 0.0f, 55, 74, 1),
    },
    k_rapids, 7, {0, 1, 2, 3, 4, -1}, 1, 0x7a91d, .count = 6, .end = 7,
};

// ============================================================ REEL (d major, 86 bpm)
// morning on the water: fingerpicked nylon and a flute tune over brushes; the intensity stem
// brings in driving strings, a marimba ostinato and toms for a fight, and the bells drop out
enum { FS_FL, FS_VIB, FS_NY, FS_EP, FS_BS, FS_DR, FS_BEL, FS_STR, FS_TK, FS_MAR };

#define REEL_A_CHORDS "D^9 | Bm9 | G^9 | A9sus4 A7 | D^9 | F#m7 B7 | Em9 | A13"
#define REEL_A_MEL "r4 o5 a b o6 d4 c+ o5 b | a4. f+ e4 d4 | r4 g a b4 o6 d4 | d2 c+4 o5 a4 |" \
                   " r4 a b o6 d4 e f+ | e4. d c+4 o5 b4 | g4 b4 a4 g4 | f+2. r4 |"
#define REEL_DRUMS "k:x.........x..... u:,.o.,.o.,.o.,.o. z:..,...,...,...,. r:....o.......o..."
#define REEL_PUSH "d:@16 T:x.....x...x..... t:........x.....x. z:o,o,o,o,o,o,o,o, k:x.....x.x......."

static const SecDef k_reel[] = {
    {"intro", 2, "D^9 | A9sus4", {
        [FS_NY]  = "a:v58 @8 02132312",
        [FS_EP]  = "p:v34",
        [FS_DR]  = "d:@16 z:..,...,...,...,.",
        [FS_BEL] = "m:o6 l8 v50 r2 a o7 d e f+ | r1 |",
    }},
    {"a", 8, REEL_A_CHORDS, {
        [FS_FL]  = "m:v90 q7 l8 " REEL_A_MEL,
        [FS_NY]  = "a:v60 @8 02132312",
        [FS_EP]  = "p:v36",
        [FS_BS]  = "b:@8 1--5-.8.",
        [FS_DR]  = "d:@16 " REEL_DRUMS,
        [FS_STR] = "p:v60 @8 X-x-X-x-",
        [FS_TK]  = REEL_PUSH,
        [FS_MAR] = "a:v56 @16 0123212301232123",
    }},
    {"a2", 8, REEL_A_CHORDS, {
        [FS_VIB] = "m:v92 q6 l8 " REEL_A_MEL,
        [FS_NY]  = "a:v58 @8 02132312",
        [FS_EP]  = "p:v34",
        [FS_BS]  = "b:@8 1--5-.8.",
        [FS_DR]  = "d:@16 " REEL_DRUMS " e:x...x...x...x...",
        [FS_BEL] = "m:o6 l8 v44 r2 a b o7 d e | r1 | r1 | r1 | r2 f+ e d o6 a | r1 | r1 | r1 |",
        [FS_STR] = "p:v60 @8 X-x-X-x-",
        [FS_TK]  = REEL_PUSH,
        [FS_MAR] = "a:v56 @16 0123212301232123",
    }},
    {"b", 8, "G^9 | F#m7 | Em9 | A13 | G^9 | F#m7 B7 | Em9 | A9sus4 A7", {
        [FS_VIB] = "m:v86 q7 l8 o5 b2 a4 g4 | f+2. e4 | g4. f+ e4 d4 | e2 c+4 o4 a4 |"
                  " o5 b4 o6 d4 c+4 o5 b4 | a2 f+4 d+4 | e4 g4 b4 o6 d4 | d2 c+4 r4 |",
        [FS_FL]  = "m:v70 q8 l2 o5 d c+ | o5 c+1 | o4 b1 | o5 c+ e | o5 d1 | o5 c+ o4 b | o4 b o5 d | o5 e1 |",
        [FS_NY]  = "s:v52 @8 d.du.udu",
        [FS_EP]  = "p:v40",
        [FS_BS]  = "b:@8 1--5-.3.",
        [FS_DR]  = "d:@16 k:x.......x....... u:,.o.,.o.,.o.,.o. r:....o.......o... e:x...x...x...x...",
        [FS_STR] = "p:v64 @8 X-x-X-x-",
        [FS_TK]  = REEL_PUSH,
        [FS_MAR] = "a:v56 @16 0123212301232123",
    }},
    {"a3", 8, REEL_A_CHORDS, {
        [FS_FL]  = "m:v92 q7 l8 " REEL_A_MEL,
        [FS_VIB] = "m:v70 q6 l8 k-12 " REEL_A_MEL,
        [FS_NY]  = "a:v60 @8 02132312",
        [FS_EP]  = "p:v36",
        [FS_BS]  = "b:@8 1--5-.8.",
        [FS_DR]  = "d:@16 ^y:o " REEL_DRUMS,
        [FS_BEL] = "m:o6 l8 v40 r1 | r1 | r1 | r1 | r1 | r1 | r1 | r2 a o7 d e f+ |",
        [FS_STR] = "p:v60 @8 X-x-X-x-",
        [FS_TK]  = REEL_PUSH,
        [FS_MAR] = "a:v56 @16 0123212301232123",
    }},
    {"count", 2, "A9sus4 | A13", {
        [FS_NY]  = "m:o3 l6 v66 q8 r2 a >d e | v72 g a b v80 >c+ e g |",
        [FS_BS]  = "m:o1 l2 v84 q8 r2 a2 | a1 |",
        [FS_EP]  = "p:v34 @8 ....X---|X-------",
        [FS_DR]  = "d:@12 z:......o,,o,,|o,,o,,o,,o,, r:......o.....|o.....o.....",
    }},
    {"end", 2, "G^9 A13 D^9 D^9 | D^9", {
        [FS_FL]  = "m:o5 l8 v94 q8 b >d c+ e f+2 | r1 |",
        [FS_VIB] = "m:o4 l8 v84 q7 b >d c+ e f+2 | r1 |",
        [FS_NY]  = "s:v74 @8 D.D.D...|........",
        [FS_BS]  = "m:o2 l4 v90 q8 g <a >d2 | ^1 |",
        [FS_STR] = "p:v52",
        [FS_BEL] = "m:o6 l16 v46 r2 r8 a >d e f+ a8 | r1 |",
        [FS_DR]  = "d:@16 u:x.o.x.o.x.......|................ k:x.......x.......|................",
    }},
};

static const SongDef s_reel = {
    "reel", "D", 86.0f, 0, 0.12f, 0.280f, 0.75f, 1.1f, 10, {
        [FS_FL]  = PM(P_FLUTE, 0.55f, -0.12f, 0.26f, 0.14f, 0.03f),
        [FS_VIB] = PL(P_VIBES, 0.70f, 0.14f, 0.24f, 0.12f),
        [FS_NY]  = PR(P_NYLON, 0.62f, -0.28f, 0.14f, 0.0f, 50, 72),
        [FS_EP]  = PR(P_EPIANO, 0.34f, 0.22f, 0.22f, 0.0f, 55, 76),
        [FS_BS]  = PR(P_FINGERBASS, 0.80f, 0.0f, 0.02f, 0.0f, 28, 0),
        [FS_DR]  = P(P_DRUMS, 1.05f, 0.0f, 0.10f, 0.0f),
        [FS_BEL] = PX(P_BELL, 0.26f, 0.30f, 0.38f, 0.24f, 0, 0, 2),
        [FS_STR] = PX(P_STRINGS, 0.42f, 0.0f, 0.36f, 0.0f, 55, 76, 1),
        [FS_TK]  = PX(P_DRUMS, 1.15f, 0.0f, 0.06f, 0.0f, 0, 0, 1),
        [FS_MAR] = PX(P_MARIMBA, 0.50f, -0.20f, 0.12f, 0.04f, 62, 84, 1),
    },
    k_reel, 7, {0, 1, 2, 3, 4, -1}, 1, 0x7ee1, .count = 6, .end = 7,
};

// ============================================================ registry

static const SongDef* const k_songs[MUS_COUNT] = {
    [MUS_TITLE] = &s_title,
    [MUS_MENU] = &s_menu,
    [MUS_PAINT] = &s_paint,
    [MUS_BUMPER] = &s_bumper,
    [MUS_TOSS] = &s_toss,
    [MUS_GLIDE] = &s_glide,
    [MUS_RESULTS] = &s_results,
    [MUS_FINALE] = &s_finale,
    [MUS_SPOT] = &s_spot,
    [MUS_SKIFF] = &s_skiff,
    [MUS_PUCK] = &s_puck,
    [MUS_BEAT_1] = &s_beat1,
    [MUS_BEAT_2] = &s_beat2,
    [MUS_BEAT_3] = &s_beat3,
    [MUS_BOCCE] = &s_bocce,
    [MUS_RAPIDS] = &s_rapids,
    [MUS_REEL] = &s_reel,
};

static AudSong* s_compiled[MUS_COUNT];

void aud_songs_init(void) {
    for (int i = 0; i < MUS_COUNT; i++) s_compiled[i] = aud_compile(k_songs[i]);
}

const AudSong* aud_song_get(int id) {
    if (id < 0 || id >= MUS_COUNT) return NULL;
    return s_compiled[id];
}
