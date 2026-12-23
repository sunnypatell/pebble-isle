# changelog

all notable changes to this project are documented here. the format follows
[keep a changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
[semantic versioning](https://semver.org/).

## [unreleased]

## [1.1.0] - 2026-12-23

a finishing pass over the whole game: every character, menu, game and mile of the island was looked at again up
close, on both widescreen and 4:3 sets, and everything that did not hold up was rebuilt. saves from 1.0.0 carry over.

### added

- a credits page in the main menu: the end of the pier at night, with sunny on the boards and five secrets to find
- peb studio: importing your miis, starting from one of the island's guests and deleting a peb can be reached from the
  menu, the import list pages through every mii instead of the first twelve, and all 13 outfits can be picked
- when a remote drops out the others can play on with a cpu in that seat, and a spare remote can take it over
- options for more eyes and hands: player colors for protanopia, deuteranopia and tritanopia, shown live as you pick
  them, and a steady camera without shake, roll or zoom rushes
- the d-pad sets off a splash burst or a spin bump like a shake does, and holding [A] keeps a raft paddling
- a new player can join between two games: a remote without a seat takes over a cpu with [A], and keeps its character
  and its party points
- a party of six games, between three and all eleven, with the playing time next to the choice
- every game says how it is won before it starts, with its own line for a solo run
- a solo run is measured against your best and the next medal, before it and after it
- docs/GAMEPLAY.md: every game in motion, with a short clip and a longer cut to watch
- the readme says what every game should cost on a real console, and which of those numbers are measured

### changed

- characters: remodeled hair, heads, hats and bodies, with clothes that bend with the body instead of tearing at it
- the island: terrain, sea, sky, trees, rocks and buildings redone, so nothing repeats, shimmers or shows its grid. the
  village has a clear tennis court, a hotel that stands on its own and a stair down from the house on the slope
- the title beach is a group of friends spending the day instead of a row of people standing about
- menus: one grid, one text size per row, titles that are sharp at any size, and [A] only ever acts on what is lit. every
  game's card stands at its own place on the island and in its own light, and screens hand over behind an angled panel
- results: the podium fills its side of the picture, with islanders around it who cheer for a player and clap for a cpu
- the four player colors differ in lightness as well as hue, light ones carry dark letters, and each player's paint has
  its own faint grain
- small text grew to a size that can be read from a sofa, tips stay up long enough to finish, and warnings pulse slowly
  instead of flickering
- the endings of paint panic, harbor havoc, river run, reel deal and sky hoops come close enough to see who won
- medals are struck metal on ribbons, and every solo ladder words its result the same way
- party: the last game counts double, the standings show game wins and say who took the lead, and the champion stays a
  secret until the ceremony, which has a new podium with a cup and can be hurried along
- everybody keeps their seat and their peb between games, parties and trips to the menu, and a peb just made is the one
  its maker plays as
- [A] plays a game again and [B] goes back to the others
- the pointer: steadier when the hand rests, quicker when it moves, and still there at the edge of the screen. one shake
  counts once, and a soft one counts too
- music: songs count the players in, tighten when a match does, turn up for the last stretch and end on their own last
  chord. bells, coins and fanfares play in tune with them, and the sounds that repeat the most got more takes
- rivals: the cpu personalities in each game win about as often as each other, no seat has an edge, and normal is a
  fair fight. they start on easy until you have a first medal
- wording: every line in the game was read again; stages say what to do, and a match is made of rounds everywhere
- a new launcher icon

### game by game

- paint panic: the winner is whoever holds the most floor, the solo stages climb steadily, and the controls are taught
  beside the clock. paint runs right up to the stone, and rollers and bombs are held in the hands
- bumper bay: a round nobody wins is played again, fewer rounds reach sudden death, and only a round that must end the
  match is called the final one. rivals on the ring raft no longer walk into its hole, and the best is counted in
  stages. a raft of trimmed planks, spray and foam that behave like water, and riders who hold on
- tiki toss: a coconut in the air at the bell still counts, and failing a stage no longer pays better than clearing it.
  the flying fish stage asks for three. a finished booth, coconuts that leave from the hand, and stages that run into
  each other without a cut
- sky hoops: matches are four laps, rivals can be beaten, medal times are worth flying for, and stars stay collected. a
  missed hoop costs as much as an off-center one where clean flying is the task, and the gold time on a stage's page is
  the one it is judged by. houses, the lighthouse and the rock arch are solid, the camera never loses a glider behind
  them, a bump right at a hoop is no longer a miss, and pilots fly in a harness with both hands on the bar
- spot on: every question has one answer you can see, a head count ends once everybody has guessed, and four players
  race to four points, so a match always has a winner. people sit, ride and dance on things that are really there, and
  the close-up always shows the guest who was found
- harbor havoc: twenty missions that climb steadily, skippers who find their way round the harbor and use their mines,
  and a fitted stone quay in dusk grey with warm light under its lanterns
- pier puck: every match goes to seven, rivals stop scoring own goals, each goal counts for whoever shot it, and the
  winning one is seen again. players hold the cue that moves their mallet, and a chalkboard keeps the score by name
- beach bocce: a match takes a little over two minutes with no dead time between throws, a tap calls a throw off
  instead of dribbling the ball, and letting go counts where the picture showed the needle. the ring stays in sight
  wherever it is laid, and the score board clear of the balls
- reel deal: a gauge that says what to do, a lost fish that says why, and twelve requests that never hang on luck. a
  strike always answers the fish that bit, a catch hooked far off to the side always comes in, fish read as fish, and
  rods bend with the line
- river run: a new stretch every time a group plays, gates that tell each crew whether they took them, and a ghost you
  can see. one river from near to far, walls with a sunny and a shady side, wet stone, real ferns, and a camera that
  rises at a drop to keep crews in sight
- bonfire beat: the drums learn how late each player's tv and hands are, and the ladder gives three tries. drummers raise
  a hand before the note and bring it down on it, grades stand beside their drum and say what went wrong, a pause holds
  the song and counts back in, a song restarted halfway begins at its first note, and guest drummers no longer decide the
  together bonus

### fixed

- a mii database copied from a real console was turned away as the wrong size; it imports now
- peb studio on a 4:3 set: the name keyboard's letters were tiny and upside down, and the eye and brow controls
  could not be read
- every power-on deals its own matches, guests and party order, where each evening used to repeat the last
- saving never freezes a frame, the game says so when a card did not take the save, and the quit prompt says whether
  your progress is safe
- a save that was cut off halfway is finished at the next start, one that can't be read is kept as `save.old` instead of
  being replaced, and a file marked read-only can be saved over
- sky hoops stages flown without a card count until you quit, and erasing all save data erases them too
- a card swapped for somebody else's while the game runs is left as it is, and one that was out for a moment keeps every
  medal it had
- on the players screen a press does one thing: [A] with the d-pad never turns a card on its way to a button, and one
  player can point while another uses the d-pad
- a peb made in the studio goes to the player who made it, whoever opened the studio
- a spare remote shows its pointer in the pause menu and in every question the game asks
- a record that already reaches a target lowered since 1.0.0 gets its medal
- quitting, reset, the power button, running out of memory and even a crash all lead back to the loader
- usb drives that need a moment to start, or keep their fat32 partition behind another one, are found
- the tv stays black until the game's first picture, where it used to show the last program's
- a scene that needs a little longer than one refresh keeps its speed instead of dropping to half
- a remote that drops, sleeps or was never calibrated no longer disturbs a match, and one that dropped out while it was
  rumbling is quiet when it comes back
- pausing never sets anything off: a throw or charge that was being held is called off, sounds that loop go quiet with
  the game, and the press that closes the menu stays in the menu
- presses during a hit-pause or a countdown are no longer lost
- photo finishes, equal scores and goals in the same instant go to the right player in every game
- results, standings, medals and records are all judged on the numbers they show, and a run the cpu flew or finished for
  you sets no record
- leaving a solo run from the pause menu keeps the stages already cleared
- the last card of a match stays up while the screen fades, where the view used to jump under it
- nobody plays against, or is watched by, their own double, and a new peb never shares a name with one in the roster
- names, callouts, stage cards and score panels keep out of each other's way, off the countdown and the match clock and
  inside the title-safe area
- soft shadows, score chips and the clock keep their shape and stay readable over any scene
- lamps, masts, posts and poles keep clear of faces, cards and text wherever the camera holds still, buoys float upright
  and nobody stands over the water
- banners and cards leave the guest you found, the ball you threw and the player who won in full view, and the welcome
  card no longer cuts through the title
- bumper bay's camera no longer circles the raft in the countdown of a solo stage, and river run's stroke ring lies on the
  waves instead of sinking into them
- each remote is read by its own pointer: with two in hand, one player's d-pad no longer changes what the other's click does
- the sea and clouds keep their pace on a console left on for hours

### performance

- models reach the gpu as triangle strips: under half the vertices, and 3.4 MB less memory for the island
- what lies in front is drawn first and the sky last, so the console never textures ground that nobody will see
- each piece of ground, sea and painted floor is blended with only what lies on it
- paint panic's floor, harbor havoc's water, reel deal's sea and resting bocce balls take less than half the cpu time
  they did
- what is out of the picture is never sent to the graphics chip, and the lagoon under bumper bay's raft is not shaded
- the program is over a quarter smaller, so less has to come off the card before the first picture
- in dolphin the splash is gone in under six seconds instead of thirteen; it holds the name until the island is
  ready, and its line shows how far along it is

### packaging and tools

- the third-party notices now credit exactly what is linked: devkitPro's libdvm with fatfs, where 1.0.0 named libfat
- the licence texts of every linked library are complete, and match the release that is linked
- the launcher entry no longer asks for full hardware access
- the same commit builds the same file on any day and any machine
- `tools/gallery.py` and `tools/clips.py` play, record and cut every picture and clip in the readme and gameplay page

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
- homebrew channel packaging with license and third-party notices
- source-available license, notice and third-party notices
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
- harbor havoc's harbor water reads as deep teal water at sunset instead of a grey haze
- records page six games at a time instead of running off the screen
- banners shrink long names to fit a 4:3 set, and button icons fade with the hint around them
- island life takes only the triangles a scene leaves under the frame budget
- peb studio's color swatches sit centered in their ring instead of crowding its top edge
- fish splashes rise and fall back as jets of water instead of popping in as a white crown
- frames no longer get heavier as a session goes on: sine and cosine of session time fell onto newlib's slow
  reduction after a few minutes; a fast reduction cut average frame cpu by a third

[unreleased]: https://github.com/sunnypatell/pebble-isle/compare/v1.1.0...HEAD
[1.1.0]: https://github.com/sunnypatell/pebble-isle/compare/v1.0.0...v1.1.0
[1.0.0]: https://github.com/sunnypatell/pebble-isle/releases/tag/v1.0.0
