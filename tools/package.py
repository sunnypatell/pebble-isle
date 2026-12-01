#!/usr/bin/env python3
"""packages build/pebble-isle.dol as a homebrew channel app.

  python tools/package.py   ->  build/dist/apps/pebble-isle/{boot.dol, meta.xml, icon.png}
                               build/dist/pebble-isle.zip (copy the apps folder to the sd root)
"""
import datetime, shutil, zipfile
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
VERSION = "1.0"


def icon(dest: Path):
    w, h, s = 128, 48, 4                      # draw at 4x, downsample for clean edges
    W, H = w * s, h * s
    y = np.linspace(0, 1, H)[:, None]
    sky = np.array([90, 170, 245]) * (1 - y) + np.array([200, 236, 255]) * y
    img = np.repeat(sky[:, None, :], W, axis=1).reshape(H, W, 3)
    sea_top = int(H * 0.68)
    img[sea_top:] = np.array([40, 150, 210])
    im = Image.fromarray(img.astype(np.uint8))
    d = ImageDraw.Draw(im)
    d.ellipse([W * 0.62, H * 0.52, W * 1.05, H * 0.95], fill=(244, 222, 170))
    d.ellipse([W * 0.68, H * 0.45, W * 0.98, H * 0.80], fill=(110, 196, 92))
    d.ellipse([W * 0.06, -H * 0.2, W * 0.24, H * 0.25], fill=(255, 236, 150))
    txt = "Pebble Isle"
    size = 30
    while True:
        font = ImageFont.truetype(str(ROOT / "assets/fonts/Fredoka.ttf"), size * s)
        font.set_variation_by_name("Bold")
        tw = d.textlength(txt, font=font)
        if tw + 8 * s <= W * 0.9 or size <= 10:
            break
        size -= 1
    x, ty = (W - tw) / 2, H * 0.58
    for dx, dy in [(0, 3 * s)]:
        d.text((x + dx, ty + dy), txt, font=font, fill=(20, 40, 90), anchor="ls", stroke_width=4 * s, stroke_fill=(20, 40, 90))
    d.text((x, ty), txt, font=font, fill=(255, 214, 64), anchor="ls", stroke_width=4 * s, stroke_fill=(214, 84, 44))
    im.resize((w, h), Image.LANCZOS).save(dest)


META = """<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<app version="1">
  <name>Pebble Isle</name>
  <coder>Pebble Isle team</coder>
  <version>{version}</version>
  <release_date>{date}</release_date>
  <short_description>Island party games for 1-4 players</short_description>
  <long_description>Five pointer party games on a sunny island, starring the Pebs.
Paint Panic, Bumper Bay, Tiki Toss, Sky Hoops and Spot On!
Make your own Peb in Peb Studio, play solo against the sample cast or with up to 4 friends.

Controls: Wii Remote pointer + A/B. Saves to sd:/pebble/.</long_description>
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
    z = ROOT / "build/dist/pebble-isle.zip"
    with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as f:
        for p in app.rglob("*"):
            f.write(p, p.relative_to(app.parent.parent))
    print(f"packaged {app} and {z}")


if __name__ == "__main__":
    main()
