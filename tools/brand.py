#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
"""launcher icon, social card and readme banner, all cut from real frames of the game.

  python tools/dtest.py build/pebble-isle.dol title_clean=1 max_frames=1500 --video 3 --name titlecam
  python tools/dtest.py build/pebble-isle.dol mode=life life_only=scout0 life_cam0=81,3.6,43,40,8.4,10,2,50 --hires 4 --name piercam
  python tools/brand.py <wide title.png> <close title.png> <pier.png>
      ->  assets/icon.png, docs/assets/social-preview.png, docs/assets/hero.jpg
"""
import sys
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageEnhance, ImageFilter, ImageFont, PngImagePlugin

ROOT = Path(__file__).resolve().parent.parent
FONTS = ROOT / "assets/fonts"


def font(name, size):
    return ImageFont.truetype(str(FONTS / name), size)


def shade(im, mask, color):
    """blends a flat color over the picture through a 0..1 mask."""
    a = np.asarray(im).astype(np.float32)
    return Image.fromarray((a * (1 - mask[..., None]) + np.array(color, np.float32) * mask[..., None]).astype(np.uint8))


def lettering(im, xy, text, f, fill, blur, dy, dark, anchor="ls"):
    s = Image.new("L", im.size, 0)
    ImageDraw.Draw(s).text((xy[0], xy[1] + dy), text, font=f, fill=255, anchor=anchor)
    s = s.filter(ImageFilter.GaussianBlur(blur))
    im = shade(im, np.asarray(s).astype(np.float32) / 255 * dark, (4, 22, 48))
    ImageDraw.Draw(im).text(xy, text, font=f, fill=fill, anchor=anchor)
    return im


def exif(title):
    e = Image.Exif()
    e[0x010E], e[0x013B], e[0x8298] = title, "Sunny Patel", "(c) 2026 Sunny Patel"
    return e


def meta(title):
    m = PngImagePlugin.PngInfo()
    for k, v in (("Title", title), ("Author", "Sunny Patel"), ("Copyright", "(c) 2026 Sunny Patel")):
        m.add_text(k, v)
    return m


def icon(wide):
    s = 6                                                   # laid out at 6x, then brought down to 128x48
    W, H = 128 * s, 48 * s
    w = wide.width
    x0, cw = int(w * 0.4350), int(w * 0.36)                 # the lighthouse stands in the gap between the words
    im = wide.crop((x0, 0, x0 + cw, int(cw * 48 / 128))).resize((W, H), Image.LANCZOS)
    im = ImageEnhance.Color(im).enhance(1.25)
    y = np.linspace(0, 1, H)[:, None].repeat(W, 1)
    im = shade(im, np.clip((y - 0.30) / 0.70, 0, 1) * 0.86, (8, 52, 104))
    f = font("BarlowCondensed-BoldItalic.ttf", 33 * s)
    while ImageDraw.Draw(im).textlength("Pebble Isle", font=f) > W * 0.9:
        f = font("BarlowCondensed-BoldItalic.ttf", f.size - 2)
    tw = ImageDraw.Draw(im).textlength("Pebble Isle", font=f)
    im = lettering(im, ((W - tw) / 2 - s, H * 0.86), "Pebble Isle", f, (255, 255, 255), 1.6 * s, 1.2 * s, 0.85)
    im.resize((128, 48), Image.LANCZOS).save(ROOT / "assets/icon.png", optimize=True, pnginfo=meta("Pebble Isle"))


def social(close):
    W, H = 1280, 640
    ch = close.width * H / W
    top = int((close.height - ch) * 0.30)
    im = close.crop((0, top, close.width, int(top + ch))).resize((W, H), Image.LANCZOS)
    im = ImageEnhance.Color(im).enhance(1.08)
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    glow = np.exp(-(((xx - W * 0.5) / (W * 0.42)) ** 2 + ((yy - H * 0.30) / (H * 0.30)) ** 2))
    im = shade(im, np.clip(glow * 0.62, 0, 1), (6, 34, 72))
    im = lettering(im, (W / 2, H * 0.36), "Pebble Isle", font("BarlowCondensed-BoldItalic.ttf", 190), (255, 255, 255), 14, 8, 0.7, "ms")
    im = lettering(im, (W / 2, H * 0.465), "Eleven party games for Wii homebrew", font("Barlow-SemiBold.ttf", 36), (255, 255, 255), 8, 3, 0.8, "ms")
    im.save(ROOT / "docs/assets/social-preview.png", optimize=True, pnginfo=meta("Pebble Isle: eleven party games for Wii homebrew"))


def hero(pier):
    W, H = 1720, 860
    pier = pier.resize((W, W * 9 // 16), Image.LANCZOS)
    im = ImageEnhance.Color(pier.crop((0, 58, W, 58 + H))).enhance(1.08)
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    glow = np.exp(-(((xx - W * 0.22) / (W * 0.30)) ** 2 + ((yy - 150) / 200) ** 2))
    im = shade(im, np.clip(glow * 0.6, 0, 1), (6, 34, 72))
    im = lettering(im, (W * 0.045, 192), "Pebble Isle", font("BarlowCondensed-BoldItalic.ttf", 176), (255, 255, 255), 13, 7, 0.7)
    im = lettering(im, (W * 0.05, 252), "Eleven party games for Wii homebrew", font("Barlow-SemiBold.ttf", 34), (255, 255, 255), 8, 3, 0.8)
    im.save(ROOT / "docs/assets/hero.jpg", quality=90, optimize=True, subsampling=0, exif=exif("Pebble Isle"))


if __name__ == "__main__":
    wide, close, pier = (Image.open(p).convert("RGB") for p in sys.argv[1:4])
    icon(wide)
    social(close)
    hero(pier)
    print("wrote assets/icon.png, docs/assets/social-preview.png and docs/assets/hero.jpg")
