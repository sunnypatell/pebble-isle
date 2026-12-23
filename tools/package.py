#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
"""packages build/pebble-isle.dol as a homebrew channel app.

  python tools/package.py   ->  build/dist/apps/pebble-isle/{boot.dol, meta.xml, icon.png}
                               build/dist/pebble-isle.zip (copy the apps folder to the sd root)
"""
import datetime, os, re, shutil, subprocess, time, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# the game and the package carry one version: src/core/version.h
VERSION = re.search(r'#define PI_VERSION\s+"([^"]+)"', (ROOT / "src/core/version.h").read_text()).group(1)


def built_at():
    """the commit's own date, so packing the same build twice gives the same zip."""
    stamp = os.environ.get("SOURCE_DATE_EPOCH", "")
    if not stamp:
        try:
            stamp = subprocess.run(["git", "log", "-1", "--format=%ct"], cwd=ROOT, capture_output=True, text=True).stdout.strip()
        except OSError:
            pass
    return datetime.datetime.fromtimestamp(int(stamp or time.time()), datetime.timezone.utc)


META = """<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<app version="1">
  <name>Pebble Isle</name>
  <coder>Sunny Patel</coder>
  <version>{version}</version>
  <release_date>{date}</release_date>
  <short_description>Island party games for 1-4 players</short_description>
  <long_description>Eleven pointer party games at an island resort, starring the Pebs.
Paint Panic, Bumper Bay, Tiki Toss, Sky Hoops, Spot On!, Harbor Havoc, Pier Puck, Bonfire Beat,
Beach Bocce, River Run and Reel Deal, with a party mode, medals and a solo challenge in every game.
Make your own Peb in Peb Studio or bring your Miis, then play solo or with up to three friends.

Controls: one Wii Remote for each player. Saves to the pebble folder on an SD card or USB drive.

Copyright (c) 2026 Sunny Patel. All rights reserved. See LICENSE.txt and THIRD_PARTY_NOTICES.md.</long_description>
</app>
"""


def main():
    dol, built = ROOT / "build/pebble-isle.dol", built_at()
    if not dol.exists():
        raise SystemExit("build first: bash tools/build.sh")
    app = ROOT / "build/dist/apps/pebble-isle"
    if app.parent.parent.exists():
        shutil.rmtree(app.parent.parent)
    app.mkdir(parents=True)
    shutil.copy(dol, app / "boot.dol")
    (app / "meta.xml").write_text(META.format(version=VERSION, date=built.strftime("%Y%m%d%H%M%S")), newline="\n")
    shutil.copy(ROOT / "assets/icon.png", app / "icon.png")
    # licence terms and third-party notices travel with every binary
    shutil.copy(ROOT / "LICENSE", app / "LICENSE.txt")
    shutil.copy(ROOT / "NOTICE", app / "NOTICE.txt")
    shutil.copy(ROOT / "THIRD_PARTY_NOTICES.md", app / "THIRD_PARTY_NOTICES.md")
    shutil.copy(ROOT / "assets/fonts/OFL.txt", app / "OFL-Barlow.txt")
    shutil.copy(ROOT / "assets/licenses/newlib.txt", app / "COPYING-newlib.txt")
    z = ROOT / "build/dist/pebble-isle.zip"
    with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as f:
        for p in sorted(app.iterdir(), key=lambda p: p.name):
            info = zipfile.ZipInfo(p.relative_to(app.parent.parent).as_posix(), built.timetuple()[:6])
            info.create_system, info.external_attr = 3, 0o100644 << 16  # unix and rw-r--r--, wherever it is packed
            f.writestr(info, p.read_bytes(), zipfile.ZIP_DEFLATED)
    print(f"packaged {app} and {z}")


if __name__ == "__main__":
    main()
