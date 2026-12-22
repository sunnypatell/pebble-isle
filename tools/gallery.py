#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
"""readme screenshots, each one a frame of a real match.

  python tools/gallery.py                      record what is missing, then cut every picture
  python tools/gallery.py --fresh reel paint   record these two again first
  python tools/gallery.py --sheet reel         a contact sheet with times, for choosing the moment

the same seed plays the same match, so a moment stays put until the game itself changes.
"""
import argparse
import io
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from PIL import Image, ImageDraw, ImageEnhance

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "docs/assets/shots"
FOUR = "mode=game players=4 humans=1 skill=1 seed=12 owner=1 music_mute=1"
TWO = FOUR.replace("players=4", "players=2")

# picture: (what to play, second to cut, title)
SHOTS = {
    "paint": (f"{FOUR} game=paint", 70.1, "Paint Panic"),
    "bumper": (f"{FOUR} game=bumper", 66.6, "Bumper Bay"),
    "glide": (f"{FOUR} game=glide", 69.0, "Sky Hoops"),
    "rapids": (f"{FOUR} game=rapids variant=4", 14.1, "River Run"),
    "beat": (f"{FOUR} game=beat variant=3", 54.0, "Bonfire Beat"),
    "toss": (f"{FOUR} game=toss", 54.6, "Tiki Toss"),
    "puck": (f"{FOUR} game=puck", 42.2, "Pier Puck"),
    "skiff": (f"{TWO} game=skiff", 42.6, "Harbor Havoc"),
    "bocce": (f"{TWO} game=bocce variant=1", 18.4, "Beach Bocce"),
    "reel": (f"{FOUR} game=reel variant=1", 70.0, "Reel Deal"),
    "spot": (f"{FOUR} game=spot", 94.6, "Spot On!"),
    "studio": ("mode=studio studio_demo=1 music_mute=1", 41.0, "Peb Studio"),
}


def footage(name):
    return ROOT / f"build/test/shot_{name}/video.mp4"


def record(name):
    cmd = [sys.executable, str(ROOT / "tools/dtest.py"), str(ROOT / "build/pebble-isle.dol"), *SHOTS[name][0].split(),
           "--video", "3", "--name", f"shot_{name}", "--timeout", "1500"]
    subprocess.run(cmd, cwd=ROOT, stdout=subprocess.DEVNULL)
    print(f"recorded {name}" if footage(name).exists() else f"{name}: no video, see build/test/shot_{name}/log.txt")


def frame(name, at):
    cmd = ["ffmpeg", "-v", "error", "-ss", f"{at:.3f}", "-i", str(footage(name)), "-frames:v", "1", "-f", "image2pipe", "-c:v", "png", "-"]
    return Image.open(io.BytesIO(subprocess.run(cmd, capture_output=True, check=True).stdout)).convert("RGB")


def cut(name):
    _, at, title = SHOTS[name]
    im = frame(name, at).resize((1280, 720), Image.LANCZOS)
    im = ImageEnhance.Color(ImageEnhance.Contrast(im).enhance(1.03)).enhance(1.06)
    exif = Image.Exif()
    exif[0x013B], exif[0x8298], exif[0x010E] = "Sunny Patel", "(c) 2026 Sunny Patel", f"Pebble Isle: {title}"
    im.save(OUT / f"{name}.jpg", quality=88, optimize=True, exif=exif)
    print(f"docs/assets/shots/{name}.jpg")


def sheet(name, every=4.0, cols=4):
    probe = ["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", str(footage(name))]
    n = int(float(subprocess.run(probe, capture_output=True, text=True, check=True).stdout) / every)
    im = Image.new("RGB", (cols * 640, (n + cols - 1) // cols * 360))
    with ThreadPoolExecutor(6) as ex:
        frames = list(ex.map(lambda i: frame(name, i * every).resize((640, 360), Image.LANCZOS), range(n)))
    for i, c in enumerate(frames):
        ImageDraw.Draw(c).text((8, 6), f"{i * every:.1f}", fill="white", stroke_width=2, stroke_fill="black", font_size=22)
        im.paste(c, (i % cols * 640, i // cols * 360))
    p = footage(name).with_name("sheet.jpg")
    im.save(p, quality=85)
    print(p)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("names", nargs="*", metavar="picture", help=", ".join(SHOTS))
    ap.add_argument("--fresh", action="store_true", help="record again even if there is footage")
    ap.add_argument("--sheet", action="store_true", help="write a contact sheet instead of the pictures")
    a = ap.parse_args()
    unknown = set(a.names) - set(SHOTS)
    if unknown:
        ap.error(f"no such picture: {', '.join(sorted(unknown))}")
    names = a.names or list(SHOTS)
    with ThreadPoolExecutor(2) as ex:
        list(ex.map(record, [n for n in names if a.fresh or not footage(n).exists()]))
    for n in names:
        if footage(n).exists():
            (sheet if a.sheet else cut)(n)
