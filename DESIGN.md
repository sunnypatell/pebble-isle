# pebble isle: design & engineering bible

an original wii party game. five pointer-driven minigames at an island resort, played by
templated characters called **pebs**. the north star is wii sports, wii sports resort and
wii fit: clean, sporty and grown-up, a game adults are happy to put on at a party. polish,
readability and game feel matter more than feature count. everything is original: no
nintendo characters, art, music or names.

## the look (v2: grown-up, not childish)

- **clean and believable.** smooth soft shading (the ramp shader with a soft terminator,
  softness ~0.35+), natural resort lighting, atmospheric fog toward the horizon. no thick
  cartoon outlines: none on terrain, sea, sky or props; characters get at most a barely-there
  edge in a darker shade of the part color.
- **pebs:** grounded proportions (head ~1/3 of height), real but simple limbs, clean minimal
  faces (simple eyes, natural brows, small nose, understated mouth). expressions read clearly
  but stay restrained; big exaggeration is saved for big moments. a cast of everyday people,
  not plush toys.
- **palette:** natural and tasteful, slightly desaturated. sand `#EAD7B0`, grass `#7DB862`,
  sea from clear turquoise to deep blue, believable sky. player slot colors (`PLAYER_COLORS`)
  are used where they carry meaning, not everywhere.
- **ui:** sharp, premium sports-broadcast design, not bubbly homebrew. light panels with small
  corner radii (4 to 8 px), thin rules, soft shadows (`d2_shadow`), angled accent bars
  (`d2_skew_rect`), generous whitespace, one cyan-blue accent (`#29B6EC`). two faces:
  `FONT_UI` (barlow semibold) for menus and body text, `FONT_DISPLAY` (barlow condensed bold
  italic) for scores, timers, banners and big numbers (`text_font()`). body text is dark grey
  with no outline; outlined text only for big in-game banners. motion is smooth ease-out.
- **labels never overlap:** every world-anchored tag or callout goes through `labels.h`, which
  stacks colliding labels with leader lines and smooths them per id.
- **tone:** confident and friendly copy ("Ready?", not "Yay!!!"). confetti and fanfare only
  for wins, medals and the party champion.
- **readability first:** someone watching from the couch should understand what is happening.

## game feel checklist (every game)

anticipation and follow-through on character actions, hit-pause (freeze 3 to 5 frames on big
impacts), light camera shake, rumble (`input_rumble`), a crisp sound on every action,
particles on impacts, score popups (`hud_popup`), a countdown (`hud_countdown`), a clear
finish moment (`hud_banner("FINISH")` or `"TIME UP"`), the music lifting in the last 10 s
(`music_set_tempo(1.12f)`), and matches that stay close and swingy to the end.

## depth (the tanks / balance bubble / resort standard)

tiny rule sets, high skill ceilings. every game needs: a verb that feels great on its own; a
mastery layer that experts exploit (ricochets, charge timing, racing lines, combo risk);
distinct opponent behaviours instead of one ai with a skill dial; and a solo **challenge
ladder** of 10 to 20 handcrafted stages that escalate like wii play's tanks missions, feeding
the medal system. a first-time player should get it in 5 seconds; an expert should still be
improving after 50 plays.

## real hardware

everything must run at 60 fps on a real wii (729 mhz broadway, hollywood gpu, 88 mb ram).
tests fail when a frame exceeds 60k triangles or 1,200 draws, or the cpu estimate exceeds
6 ms average / 12 ms peak (dolphin's timing is approximate, so this keeps ~2.5x headroom).
use `peb_draw_lod` for crowds, build meshes at init, never allocate per frame, and prefer
fewer, larger meshes. libogc's paired-single gu* math is disabled engine-wide (see common.h).

## controls

must be fully playable with **dolphin's default keyboard/mouse mapping** and a real wii remote:
pointer = mouse, A = left click, B = right click, shake = middle click, 1/2 = keys 1/2,
+/- = E/Q, home = enter, d-pad = arrows. design around **pointer + A (+ B)**. shake or tilt
may add flourish but never be required for basic play. menus also work with the d-pad.

## structure

- a match is 60 to 120 s. the menus/party flow (src/screens) show the intro card; the game
  itself runs countdown, play, the finish banner (~2 s) and then returns `true` from `update`.
- 1 to 4 participants. cpu slots fill the rest, with skill 0 (easy), 1 (normal) and 2 (hard).
  cpu ai must feel human: reaction delays, imperfect aim scaled by skill, no cheating
  knowledge, varied personalities. easy must be beatable by a child, hard should challenge an adult.
- `MatchResult.score` ranks players (higher is better). `label` is what the results screen
  prints. `record_score` is the best human score for records (or -1).

## engine (src/core, owned by the integrator)

| header | what |
|---|---|
| `gfx.h` | gx renderer: camera, viewports (split screen), toon/soft/unlit/textured mesh draws, inverted-hull outlines, procedural mesh builder (`mb_*`), textures, billboards, blob shadows, 3d insets inside ui, `gfx_project` / `gfx_pick_plane` |
| `draw2d.h` | antialiased 2d: rounded rects, gradients, shadows, circles, rings, stars, images, outlined text, controller glyphs, player pointers |
| `input.h` | wii remote pads (`g_pad[chan]`): pointer in ui coords, buttons/edges, accel, shake, nunchuk, rumble. synthetic mode for test bots (`sim_*`) |
| `audio.h` | synthesized sfx + music (`sfx_play`, `music_play`, `music_set_tempo`) |
| `pebs.h` | characters: `peb_draw(peb, pose, world_mtx)`, anims, faces, portraits |
| `crowd.h` | crowd-scale lod rendering (`peb_draw_lod`) and the built-in sample cast (`peb_sample`) used for cpus and crowds |
| `world.h` | the island, sky, sea, times of day, props, landmark spots with guaranteed flat clearings |
| `fx.h` | particles |
| `hud.h` | shared match hud (countdown, timer, score chips, banners, popups, tags, hints) |
| `game.h` | `GameDef` (the minigame contract), `MatchSetup`, `MatchResult` |
| `app.h` | scenes with fade transitions; fixed 60 hz step |
| `save.h` | roster of saved pebs, records, volumes on sd:/pebble/save.dat |
| `test.h` | autotest: script keys, `test_shot`, `test_log`, `test_expect`, `test_finish` |

conventions: right-handed, y up; ui space is `UI_W x 480` (854 on 16:9); meshes are built
once at init (never per frame); dynamic meshes write `m->pos`/`m->nrm`, then `DCFlushRange`
plus `GX_InvVtxCache()`. budget on real wii: under ~40k triangles per frame, no per-frame
malloc, game logic under ~6 ms (the test log prints an emulated cpu estimate).
draw order: camera, sky, opaque (island/arena/characters), sea, particles, then `d2_begin()` and 2d.

## build & test (all from a worktree root)

```sh
bash tools/build.sh                                   # full game -> build/pebble-isle.dol
bash tools/build.sh GAME=paint OUT=build/paint        # one minigame only, boots straight into it
python tools/dtest.py build/paint/pebble-isle.dol mode=game game=paint players=4 skill=1 seed=7 --name paint_s7
```

`dtest.py` boots dolphin headless in a throwaway user dir, the game reads the script from
the virtual sd card, plays itself with synthetic input, saves screenshots + `log.txt` and
powers off. results land in `build/test/<name>/` (`shots/*.png`, `contact.png`, `log.txt`).
look at the screenshots (they are the ground truth), not just the PASS line. docker always
runs with `--rm`; never leave containers behind.

autotest keys: `mode=game|flow|gallery|pebs|world|studio`, `game=<id>`, `players`, `humans`,
`skill`, `seed`, `max_frames`, `shot_every`. in autotest every human slot must be driven by
the game's **test bot** (synthetic pointer/buttons via `sim_*` on that slot's pad), so the
real input path is exercised end to end.

## the games

| id | title | where | one line |
|---|---|---|---|
| `paint` | Paint Panic | `SPOT_PLAZA` | point to run, A to lob paint bombs; own the most floor in 75 s |
| `bumper` | Bumper Bay | `SPOT_BAY` | ride bumper tubes on a shrinking raft; charge-dash rivals into the sea |
| `toss` | Tiki Toss | `SPOT_PIER_END` (golden hour) | everyone aims at the same carnival booth; lob coconuts at moving tikis |
| `glide` | Sky Hoops | whole island | glider race through rings around the island, split screen for humans |
| `spot` | Spot On! | all over the island | crowd-spotting rounds with varied rules; race rivals to point out the right peb |
