#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
"""packages build/pebble-isle.dol as a homebrew channel app.

  python tools/package.py   ->  build/dist/apps/pebble-isle/{boot.dol, meta.xml, icon.png}
                               build/dist/pebble-isle.zip (copy the apps folder to the sd root)
"""
import datetime, re, shutil, zipfile
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
# the game and the package carry one version: src/core/version.h
VERSION = re.search(r'#define PI_VERSION\s+"([^"]+)"', (ROOT / "src/core/version.h").read_text()).group(1)


def icon(dest: Path):
    w, h, s = 128, 48, 4                      # draw at 4x, downsample for clean edges
    W, H = w * s, h * s
    y = np.linspace(0, 1, H)[:, None]
    sky = np.array([22, 92, 170]) * (1 - y) + np.array([96, 170, 226]) * y
    img = np.repeat(sky[:, None, :], W, axis=1).reshape(H, W, 3)
    img[int(H * 0.74):] = np.array([14, 78, 132])
    im = Image.fromarray(img.astype(np.uint8))
    d = ImageDraw.Draw(im)
    # horizon island silhouette and a cyan broadcast accent bar
    d.polygon([(W * 0.60, H * 0.74), (W * 0.72, H * 0.60), (W * 0.84, H * 0.56), (W * 0.97, H * 0.74)], fill=(58, 112, 70))
    d.polygon([(0, H * 0.80), (W * 0.40, H * 0.80), (W * 0.37, H * 0.86), (0, H * 0.86)], fill=(41, 182, 236))
    txt = "Pebble Isle"
    size = 32
    while True:
        font = ImageFont.truetype(str(ROOT / "assets/fonts/BarlowCondensed-BoldItalic.ttf"), size * s)
        tw = d.textlength(txt, font=font)
        if tw <= W * 0.86 or size <= 10:
            break
        size -= 1
    x, ty = (W - tw) / 2, H * 0.60
    d.text((x + 2 * s, ty + 2 * s), txt, font=font, fill=(6, 30, 66), anchor="ls")
    d.text((x, ty), txt, font=font, fill=(255, 255, 255), anchor="ls")
    im.resize((w, h), Image.LANCZOS).save(dest)


META = """<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<app version="1">
  <name>Pebble Isle</name>
  <coder>Sunny Patel</coder>
  <version>{version}</version>
  <release_date>{date}</release_date>
  <short_description>Island party games for 1-4 players</short_description>
  <long_description>Eleven pointer party games at an island resort, starring the Pebs.
Paint Panic, Bumper Bay, Tiki Toss, Sky Hoops, Spot On!, Harbor Havoc, Pier Puck, Bonfire Beat,
Beach Bocce, River Run and Reel Deal, with a party mode, medals and a solo ladder in every game.
Make your own Peb in Peb Studio or bring your Miis, then play solo or with up to 4 friends.

Controls: Wii Remote pointer + A/B. Saves to sd:/pebble/ (or usb:/pebble/).

Copyright (c) 2026 Sunny Patel. All rights reserved. See LICENSE.txt and THIRD_PARTY_NOTICES.md.</long_description>
  <ahb_access/>
</app>
"""


def main():
    dol = ROOT / "build/pebble-isle.dol"
    if not dol.exists():
        raise SystemExit("build first: bash tools/build.sh")
    app = ROOT / "build/dist/apps/pebble-isle"
    if app.parent.parent.exists():
        shutil.rmtree(app.parent.parent)
    app.mkdir(parents=True)
    shutil.copy(dol, app / "boot.dol")
    (app / "meta.xml").write_text(META.format(version=VERSION, date=datetime.date.today().strftime("%Y%m%d%H%M%S")), newline="\n")
    icon(app / "icon.png")
    # licence terms and third-party notices travel with every binary
    shutil.copy(ROOT / "LICENSE", app / "LICENSE.txt")
    shutil.copy(ROOT / "NOTICE", app / "NOTICE.txt")
    shutil.copy(ROOT / "THIRD_PARTY_NOTICES.md", app / "THIRD_PARTY_NOTICES.md")
    shutil.copy(ROOT / "assets/fonts/OFL.txt", app / "OFL-Barlow.txt")
    z = ROOT / "build/dist/pebble-isle.zip"
    with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as f:
        for p in app.rglob("*"):
            f.write(p, p.relative_to(app.parent.parent))
    print(f"packaged {app} and {z}")


if __name__ == "__main__":
    main()
