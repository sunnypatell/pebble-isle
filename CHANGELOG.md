# changelog

all notable changes to this project are documented here. the format follows
[keep a changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
[semantic versioning](https://semver.org/).

## [unreleased]

## [1.0.0] - 2026-12-04

### added

- gx engine: toon-ramp lighting with soft terminator, inverted-hull outlines, procedural mesh builder,
  textures, billboards, blob shadows, 3d insets inside ui
- anti-aliased 2d layer with two baked typefaces (barlow ui, barlow condensed display), broadcast-style
  skewed bars, controller glyphs and player pointers
- wii remote input with a synthetic mode for test bots; scenes with fades; saves; particles; shared hud
- overlap-free world-anchored labels
- medals and studio unlocks progression
- headless dolphin test harness: hidden desktop, emulated sd scripts, efb screenshots, cpu-fault mapping
  via addr2line, and a real-wii frame budget
- homebrew channel packaging with licence and third-party notices
- source-available licence, notice and third-party notices
- the island: mountain, waterfall gorge, town, marina, pier and lighthouse at five times of day
- menus, player select, free play, party mode with standings and a trophy ceremony, records, options, about
- synthesized soundtrack and sound effects, ambience beds by day and night, surface footsteps, a beat clock
- paint panic, tiki toss and bumper bay, each with cpu personalities and a solo challenge ladder
- real projected shadows, glossy materials, glow and batched particles
- exact heap accounting with a memory budget in every automated run
- checksummed saves with an automatic backup, per-game save data and a save self-test
- 50 hz pal pacing (two simulation steps on every fifth frame) and the console's burn-in dimming
- automated detection of text outside the title-safe area and of silent stretches
- ways to play: games can offer variants (pier puck: two teams or free-for-all) picked on the intro card
- characters can hold things: drummers strike with alternating hands, anglers hold their rods, rafters their
  paddles, and an underarm bowling animation gives beach bocce its real throw
- the plaza's regulars gather to watch paint panic; spot on keeps passers-by out of its crowds
- bonfire beat: a four-player drum circle by the fire at night, charted from the songs themselves, with three songs,
  cpu drummers, call and answer, solos, a shared fire multiplier, a timing setup and a twelve-stage ladder
- beach bocce: turn-based precision on sand that rolls differently dry, wet and trodden, with a measuring tape,
  four cpu personalities, a physical underarm throw and fifteen trick-shot stages
- island life: strollers, sitters, swimmers, anglers and a market by a daily rhythm, boats and wildlife, and
  onlookers that gather round a game and cheer, gasp and applaud; the player's own miis walk the island
- river run: rafts down twelve stretches of the gorge on one shared screen, steered by pointer or tilt, with
  currents, eddies, drops, speed gates, cpu crews and a medal ladder of time trials
- reel deal: cast, read the bite and play the fish against the line off the pier, twenty-four species with their
  own haunts and baits, four anglers at once, a biggest-haul or trophy-fish match and twelve requests to fill

### fixed

- matrix corruption mid-match by using libogc's plain-c matrix math everywhere
- pal consoles now run at 60 hz when eurgb60 is allowed
- name tags and score pop-ups stay inside the title-safe area, and matches now fail any run that puts text outside it
- overlong taglines no longer shrink to unreadable text on the intro card
- harbor havoc's harbour water reads as deep teal water at sunset instead of a grey haze
- records page six games at a time instead of running off the screen
- banners shrink long names to fit a 4:3 set, and button icons fade with the hint around them
- island life takes only the triangles a scene leaves under the frame budget
- peb studio's colour swatches sit centred in their ring instead of crowding its top edge
- fish splashes rise and fall back as jets of water instead of popping in as a white crown
- frames no longer get heavier as a session goes on: sine and cosine of session time fell onto newlib's slow
  reduction after a few minutes; a fast reduction cut average frame cpu by a third

[unreleased]: https://github.com/sunnypatell/pebble-isle/compare/v1.0.0...HEAD
[1.0.0]: https://github.com/sunnypatell/pebble-isle/releases/tag/v1.0.0
