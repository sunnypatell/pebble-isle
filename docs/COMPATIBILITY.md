# Compatibility

Pebble Isle targets every Wii, launched from the Homebrew Channel. So far it has only run in
Dolphin. This page says what differs between consoles, how the game handles each difference, what
the automated suite covers, and what still needs a check on real hardware.

## Consoles

Every model shares the same processor, graphics chip and 88 MB of memory (24 MB + 64 MB), so
the game itself runs identically. The colors of the original model are cosmetic.

| Console | What is different | How the game handles it |
| :--- | :--- | :--- |
| **Wii** (RVL-001, any color) | the reference model: SD slot, component and composite video, GameCube ports | nothing special |
| **Wii Family Edition** (RVL-101) | no GameCube ports | the game never uses them |
| **Wii Mini** (RVL-201) | no SD slot, no Wi-Fi, composite video only (480i / 576i) | saves and an exported Mii database are read from a USB drive; interlaced video is a tested mode |
| **Wii U** in Wii mode | no GameCube ports, HDMI output | nothing special |

## Video

The game uses whatever mode the console reports and lays its interface out in a fixed virtual
space, so every mode shows the same picture.

| Mode | Handling | Tested |
| :--- | :--- | :---: |
| 480i (composite, the default) | native | yes |
| 480p (component) | native | yes |
| PAL 576i at 50 Hz | game time stays 60 steps a second: two steps on every fifth frame | yes |
| PAL at 60 Hz (EuRGB60) | selected automatically when the console allows it | yes |
| 16:9 and 4:3 | separate layouts, both inside the title-safe area | yes |

Text, scores and buttons stay inside a title-safe margin, because older televisions crop the
edge of the picture. Any match or menu run that draws text outside it
fails the suite.

## Regions

| Region | Notes | Tested |
| :--- | :--- | :---: |
| North America, Europe | no special handling | yes |
| Japan | Mii names in kana are shown in romaji, because the game's typefaces are Latin | yes |
| Korea | Mii names in hangul are shown in revised romanization | yes |

Any name the game cannot represent becomes "Mii" followed by its slot number.

## Memory

The game budgets 40 MB of heap out of the 88 MB the console has. Every automated run counts
each allocation exactly and fails if the peak goes over. Buffers the graphics chip or audio
hardware read are aligned to 32 bytes and may live in either memory region.

## Storage

Saves live in a `pebble` folder on the SD card, or on a USB drive when there is no card. A save
is checksummed, written beside the old file and swapped in only once complete, and the previous
file is kept as a backup. A swap cut off halfway is finished at the next start, and a save the game
can't read is renamed to `save.old` instead of being replaced. Writing happens in the background, so
it never holds up a frame.

Without any storage the game still runs; progress counts until you quit, and the menu says so once.
A card that is full, locked or pulled out is noticed too, and put to use again once it is back. A
card that already holds somebody else's progress is left alone.

One file switches the game into its test mode: with `pebble/autotest.txt` on the card it plays itself
and turns the console off at the end. It loads and saves in `pebble/test/` while it does, so nobody's
progress is touched. Delete the file to play.

## Controllers

A Wii Remote is all the game needs: pointer, A, B and the D-pad. A Wii Remote Plus works the same
way. A Nunchuk is optional: in Harbor Havoc its stick steers and Z drops a mine. Motion gestures are
always a second way to do something the pointer and buttons can also do: a shake has the D-pad beside
it, the underarm throw in Beach Bocce has the meter. A remote that drops mid-match pauses the game
with a reconnect prompt, and a spare one can take over its seat. One that was never calibrated reads
as being at rest instead of sending the game impossible values.

The pointer is steadied by speed: it rests when the hand does and keeps up when it moves. It holds its
place through moments when the remote can't see the sensor bar, and during a shake.

## Leaving the game

Quit, the reset button and the power button all finish pending saves, stop the motors and let go
of the card first. Quit and reset return to the Homebrew Channel or whatever else launched the
game. Running out of memory goes back there as well, and a crash shows its report for 15 seconds
and then does the same, so nothing ends in having to pull the plug.

## Miis

The game imports the console owner's Miis and rebuilds each one as a character in its own art
style. It never contains or draws Nintendo's Mii artwork.

Two sources are read, in this order:

1. **A database on the SD card or USB drive**: `pebble/RFL_DB.dat`. This is the dependable path
   on every console. A Wii Mini has no card slot and reads it from the USB drive.
2. **The console's own Mii database**: `/shared2/menu/FaceLib/RFL_DB.dat` in its system memory. The
   file for the card is a copy of this one, for example out of a NAND backup.

They are read while the game starts, so your Miis walk the island, and again in Peb Studio, where you
can turn any of them into a Peb of your own.

Either way the file must be complete, with the right signature and checksum, and every Mii is checked
field by field before it becomes a character: out-of-range values hide that Mii or are clamped,
so a damaged database cannot crash the game. If the console's copy cannot be read, the studio
says so and the card path still works.

The suite imports eight databases through the console path: a normal one, a full one, an empty
one, one the length a console writes, one with hostile values behind a valid checksum, a bad
checksum, a cut-off file and garbage. The normal and the hostile one are read from a card as well.

## What the suite cannot prove

Dolphin is more permissive than a console, so these need one pass on real hardware:

- reading the console's own Mii database from a Homebrew Channel app (if it is refused, the
  card path is the answer)
- pointer feel, rumble strength and motion gestures with a real remote (the suite plays with simulated
  hands, steady to shaky, through the same decoder a real remote uses)
- frame rate under load (the suite enforces a conservative budget instead, and the readme
  [estimates every scene](../README.md#on-a-real-wii))
- picture on a real interlaced television, and overscan on an older set
- the USB storage path on a Wii Mini

## Distribution

The supported package is the Homebrew Channel folder built by `tools/package.py`
(`apps/pebble-isle/`), which USB Loader GX and WiiFlow can also launch from their homebrew
menus. No Nintendo keys, system files or loaders are part of this repository or its releases.
