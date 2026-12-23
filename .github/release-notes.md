Eleven pointer party games on one sunny island, for one to four players, written from scratch for the Wii.

### New in 1.1.0

The same eleven games, finished.

- **A new look from end to end.** Characters, sea, sky, trees and buildings were rebuilt, by day, at sunset and at night.
- **Better parties.** Six games is the new length, the last one counts double, and nobody knows the champion before the ceremony. Whoever turns up late takes over a CPU between two games.
- **Fairer matches.** Every CPU rival has a style that can win, no seat has an edge, and close finishes go to the right player.
- **Better solo runs.** The ladders climb steadily, the card shows what the next medal takes, and leaving early keeps every stage you cleared.
- **Music that plays along.** Songs count you in, tighten when a match does and end on their own last chord.
- **Easier to hold.** The pointer rests when your hand does, one shake counts once, and the drums learn how late your TV is.
- **Options for more eyes and hands.** Player colors for protanopia, deuteranopia and tritanopia, a steady camera, bigger text, and buttons for everything that needed a shake or fast tapping.
- **All your Miis.** A Mii database copied from a console imports now (1.0.0 turned it away), and Peb Studio lists everyone in it.
- **A dead battery no longer stops the party.** A CPU can hold the seat until that remote, or a spare one, is back.
- **A faster start.** In Dolphin the title is there in under six seconds, where 1.0.0 took thirteen.
- **A credits page.** The end of the pier at night, with five secrets to find.

See every game in motion on the [gameplay page](https://github.com/sunnypatell/pebble-isle/blob/main/docs/GAMEPLAY.md), or read the full [changelog](https://github.com/sunnypatell/pebble-isle/blob/main/CHANGELOG.md).

### Install

1. Unzip [pebble-isle.zip](https://github.com/sunnypatell/pebble-isle/releases/download/v1.1.0/pebble-isle.zip) and copy its `apps` folder to the root of your SD card or USB drive.
2. Start **Pebble Isle** from the Homebrew Channel. WiiFlow and USB Loader GX list it too.

**Updating from 1.0.0:** do the same and let it replace the old files. Pebs, medals and records are kept in the `pebble` folder next to `apps` and carry over.

**In Dolphin:** open `apps/pebble-isle/boot.dol` with *File > Open*. The mouse is the pointer, left click is A and right click is B.

One build runs in every region, at 50 or 60 Hz, in 480i, 576i or 480p, on 16:9 and 4:3. All it needs is a Wii Remote for each player.

### Good to know

- **It has not been run on a real Wii yet**, only in Dolphin. By [my estimates](https://github.com/sunnypatell/pebble-isle#on-a-real-wii) it holds 60 frames a second on the console. If you play it on one, [tell me](https://github.com/sunnypatell/pebble-isle/issues/new?template=console_report.yml) which model it was and how it ran.
- **The console may refuse to share its Miis with the game.** If Peb Studio says so, put an exported `RFL_DB.dat` in the `pebble` folder.
- **Sky Hoops matches are always four laps now.** Some were three in 1.0.0, so an old best time can be hard to beat.
- **There is no disc image.** Pebble Isle is a Homebrew Channel app, built without Nintendo's development kit, keys or files.
- The notices in this zip credit the storage library that is really linked, devkitPro's libdvm with FatFs. The 1.0.0 zip named libfat.
