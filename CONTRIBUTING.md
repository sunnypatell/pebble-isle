# contributing to pebble isle

thanks for your interest. pebble isle is a source-available project owned by sunny patel, so please read the
terms below before opening a pull request.

## contribution terms

by submitting any contribution (code, assets, documentation, issues or suggestions) you agree to the
contribution terms in section 3 of the [LICENSE](LICENSE): the contribution is assigned to the author (or,
where assignment isn't possible, exclusively licensed to them), it is your own original work, and it does not
infringe anyone else's rights. if you can't agree to that, please open an issue describing the idea instead.

contributions must never include nintendo material (code, art, audio, characters, fonts or data), nor
anything copied from other games.

## setup

you need docker, python 3.11+ with pillow and numpy, and (for the headless tests) dolphin 2609 or newer.

```bash
bash tools/build.sh                                              # build/pebble-isle.dol
python tools/dtest.py build/pebble-isle.dol mode=gallery         # quick engine smoke test
python tools/dtest.py build/pebble-isle.dol mode=game game=paint # one minigame end to end
python tools/check_headers.py                                    # licence headers
```

## the bar for a change

- **evidence, not description.** pull requests include the `dtest.py` runs that exercise the change and the
  screenshots that show it. "works on my machine" isn't evidence.
- **real hardware.** runs must stay inside the frame budget the harness enforces (60k triangles,
  1,200 draws, 6 ms average cpu). no per-frame allocation.
- **the design bible.** visual and game-feel changes follow [DESIGN.md](DESIGN.md).
- **licence headers.** every new source file starts with:
  ```c
  // SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
  // Copyright (c) 2026 Sunny Patel. All rights reserved.
  ```
- **conventional commits**, lowercase, one concern per commit: `feat(paint): ...`, `fix(core): ...`.
