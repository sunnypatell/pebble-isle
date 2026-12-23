# pebble isle: design & engineering bible

an original wii party game. eleven minigames at an island resort, played by templated
characters called **pebs**. the bar is a pack-in title: something that could ship in the box
with the console and be judged next to wii sports resort, wii play and wii fit, and come out
ahead. clean, sporty and grown-up, a game adults are happy to put on at a party. every detail
counts, from the island skyline down to the pebbles in the sand and the click of a button.
everything is original: no nintendo characters, art, music, names or data.

it is a wii game first: 60 fps on the real console is the hard constraint. it must also be
beautiful on a pc in dolphin at high internal resolution, so nothing may rely on 480p to hide
it: smooth silhouettes, mip-mapped textures with real detail, crisp type, clean edges.

## the look (v2: grown-up, not childish)

- **clean and believable.** smooth soft shading (the ramp shader with a soft terminator,
  softness ~0.35+), natural resort lighting, atmospheric fog toward the horizon. no cartoon
  outlines anywhere: shape comes from light, shadow and color.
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
- **title-safe area:** tvs crop the edge of the picture. no text, score, button or icon may sit
  outside x in [`UI_SAFE_X`, `UI_W - UI_SAFE_X`] and y in [`UI_SAFE_Y`, `UI_H - UI_SAFE_Y`]
  (32 and 24 ui px). backgrounds and scenery still fill the whole frame.
- **grounded:** nothing floats. every character and prop has a contact shadow, and things that
  touch (feet on sand, hulls in water, posts in grass) show it.

## sound is everywhere

silence is only allowed on a black loading frame. every screen has music or an ambience bed
(`audio_ambience`), every button, hover, slider, panel and transition has its own cue, feet
make surface-correct steps (`sfx_footstep`), and every game action, hit, miss, pickup, near
miss and crowd reaction is audible. one sound per action, never two stacked. pausing ducks
the mix instead of cutting it.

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
+/- = E/Q, home = enter, d-pad = arrows. design around **pointer + A (+ B)**. swing, tilt and
shake are welcome as a second, physical way to do the same thing on a real remote (a throw you
can also charge with A, a raft you can also steer with the pointer), never the only way. menus
also work with the d-pad. a remote that drops mid-match pauses the game until it is back, and the
others can choose to play on while a cpu covers for it.

## structure

- a match is about one to two and a half minutes. the menus/party flow (src/screens) show the intro card; the game
  itself runs countdown, play, the finish banner (~2 s) and then returns `true` from `update`.
- 1 to 4 participants. cpu slots fill the rest, with skill 0 (easy), 1 (normal) and 2 (hard).
  cpu ai must feel human: reaction delays, imperfect aim scaled by skill, no cheating
  knowledge, varied personalities. easy must be beatable by a child, hard should challenge an adult.
- `MatchResult.score` ranks players (higher is better). `label` is what the results screen
  prints. `record_score` is the best human score for records (or -1).

## engine (src/core)

| header | what |
|---|---|
| `gfx.h` | gx renderer: camera, viewports (split screen), toon/soft/unlit/textured mesh draws, procedural mesh builder (`mb_*`), textures, billboards, blob shadows, 3d insets inside ui, `gfx_project` / `gfx_pick_plane` |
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
| `save.h` | roster of saved pebs, records, volumes on sd:/pebble/save.dat, written in the background |
| `storage.h` | the card or usb drive under the saves: background writes, a backup, a card that comes and goes |
| `strip.h` | joins triangles into strips and packs them as display lists (`mb_end` does this for every built mesh) |
| `test.h` | autotest: script keys, `test_shot`, `test_log`, `test_expect`, `test_finish`, determinism digests, `test_exempt_frame` |
| `labels.h` | world-anchored tags that stack instead of overlapping |
| `progress.h` | medals, stars and studio unlocks |
| `mem.h` | `pi_alloc` / `pi_free` (checked, zero-filled, aligned) and exact heap counters |

conventions: right-handed, y up; ui space is `UI_W x 480` (854 on 16:9); meshes are built
once at init (never per frame); dynamic meshes write `m->pos`/`m->nrm`, then `DCFlushRange`
plus `GX_InvVtxCache()`. allocate with `pi_alloc`, release with `pi_free` / `mesh_free` /
`tex_free`, and never allocate per frame. `mtx_trs_local` sizes a part along its own axes
(use it for new work); `mtx_trs_euler` scales along the parent's axes and is kept for
existing art. draw order: camera, sky, opaque (island/arena/characters), sea, particles, then
`d2_begin()` and 2d. split screen sets `world_set_detail` for its view count.

## build & test (from the repo root)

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

autotest keys: `mode=game|flow|splash|gallery|pebs|world|life|studio|render|savetest|miitest`, `game=<id>`,
`players`, `humans`, `skill`, `variant`, `seed`, `max_frames`, `shot_every`, `leakcheck=1`. in
autotest every human slot must be driven by the game's **test bot** (synthetic pointer/buttons via
`sim_*` on that slot's pad), so the real input path is exercised end to end.

### merge gates (every game, on its final binary with main merged in)

- 1, 2, 3 and 4 players; all-cpu and all-human (bots); skills 0, 1 and 2; the solo ladder
- `--repeat 2` gives identical digests (`test_digest*` over positions, scores and rng)
- `leakcheck=1` returns the heap to the same size (at most 256 bytes of drift)
- `fuzz=1`: random pointer jumps, button mashing and pad drops with per-frame invariant checks
  (no nan/inf, everything inside the arena, counts consistent, timers monotonic)
- `--aspect 4:3`, a mid-match pause and a mid-match disconnect
- the frame budget (60k triangles, 1,200 draws, 6 / 12 ms cpu, 40 mb heap) in every frame
- zero text outside the title-safe area, no overlapping labels, no silent stretch
- fun metrics from at least 12 seeded matches: lead changes, final margins, win spread across
  cpu personalities, and a human-skill bot against easy / normal / hard for medal calibration
- contact sheets for review: the screenshots are the ground truth

work on a branch (`feat/<name>`, `fix/<name>`) and merge main before asking for review. the harness
runs at most four dolphin instances at once on one machine and queues the rest.

## the games

| id | title | where | one line |
|---|---|---|---|
| `paint` | Paint Panic | `SPOT_PLAZA` | point to run, A to lob paint bombs; own the most floor in 75 s |
| `bumper` | Bumper Bay | `SPOT_BAY` | ride bumper tubes on a shrinking raft; charge-dash rivals into the sea |
| `toss` | Tiki Toss | `SPOT_PIER_END` (golden hour) | everyone aims at the same carnival booth; lob coconuts at moving tikis |
| `glide` | Sky Hoops | whole island | glider race through hoops around the island, split screen for humans |
| `spot` | Spot On! | all over the island | crowd-spotting rounds with varied rules; race rivals to point out the right peb |
| `skiff` | Harbor Havoc | the harbor, sunset | steer a motor skiff, aim with the pointer, bank cannonballs off the sea walls; 20 solo missions |
| `bocce` | Beach Bocce | `SPOT_BEACH` | turn-based precision: throw closest to the jack, knock rivals away, read the sand |
| `puck` | Pier Puck | the pier deck | pointer-driven mallets on a slick deck table; 1v1, 2v2 or free-for-all, first to seven (three solo) |
| `reel` | Reel Deal | off the pier, morning | cast, read the bite, play the fish against the line; biggest haul wins |
| `rapids` | River Run | the gorge river | steer a raft down white water on one shared screen; rocks, eddies and speed gates |
| `beat` | Bonfire Beat | the beach at night | drum circle rhythm game around the fire, four players at once |
