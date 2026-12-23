#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
"""readme screenshots, each one a frame of a real match.

  python tools/gallery.py                      record what is missing, then cut every picture
  python tools/gallery.py --fresh reel paint   record these two again first
  python tools/gallery.py --sheet reel         a contact sheet with times, for choosing the moment

the same seed plays the same match, so a moment stays put until the game itself changes: then the
digest differs and the cut says so. tools/clips.py takes its clips from the same recordings.
"""
import argparse
import io
import re
import shlex
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from PIL import Image, ImageDraw, ImageEnhance

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "docs/assets/shots"
FOUR = "mode=game players=4 humans=1 owner=1 skill=1"
TWO = FOUR.replace("players=4", "players=2")
NO_DIGEST = "811c9dc5"                   # what a run of the menus logs

# recording: (title, what to play, digest of the match the moments were chosen from, empty = not chosen yet)
MATCHES = {
    "paint": ("Paint Panic", f"{FOUR} game=paint seed=12", "c81ac9c9"),
    "bumper": ("Bumper Bay", f"{FOUR} game=bumper seed=1 botskill=2", "5cf4c9dc"),
    "glide": ("Sky Hoops", f"{FOUR} game=glide seed=12", "3428487d"),
    "rapids": ("River Run", f"{FOUR} game=rapids seed=12 variant=9 bot_skill=2", "5d75c2ad"),
    "beat": ("Bonfire Beat", f"{FOUR} game=beat seed=12 variant=3", "b22cefbe"),
    "toss": ("Tiki Toss", f"{FOUR} game=toss seed=12 bot_skill=2", "3eeb2844"),
    "puck": ("Pier Puck", f"{FOUR} game=puck seed=12 bot_skill=2", "b2e6c6d3"),
    "skiff": ("Harbor Havoc", f"{TWO} game=skiff seed=3 bot_skill=2", "feec6ca0"),
    "bocce": ("Beach Bocce", f"{TWO} game=bocce seed=12 variant=1 bot_skill=2", "edcd9541"),
    "reel": ("Reel Deal", f"{FOUR} game=reel seed=12 variant=1 bot_skill=2", "16e11674"),
    "spot": ("Spot On!", f"{FOUR} game=spot seed=12 bot_skill=1", "10a88f46"),
    "studio": ("Peb Studio", "mode=studio studio_demo=1", NO_DIGEST),
    "credits": ("Credits", "mode=flow 'do1=scene:title go:credits scene:credits wait:2 aim:600,80 wait:0.3' "
                "'do2=draw:645,212 draw:526,124 draw:674,124 draw:555,212 draw:600,80 wait:0.4' "
                "'do3=click:credits.1 click:credits.2 click:credits.3 click:credits.4 click:credits.5' "
                "'do4=click:credits.6 click:credits.7 click:credits.8 click:credits.9 click:credits.10' "
                "'do5=hover:credits.sunny wait:13'", NO_DIGEST),
}

# picture: the second to cut
SHOTS = {
    "paint": 72.3, "bumper": 66.6, "glide": 68.8, "rapids": 15.45, "beat": 54.2, "toss": 57.2,
    "puck": 42.2, "skiff": 27.0, "bocce": 43.9, "reel": 45.2, "spot": 94.6, "studio": 34.6,
}


def footage(name):
    return ROOT / f"build/test/shot_{name}/video.mp4"


def record(name):
    cmd = [sys.executable, str(ROOT / "tools/dtest.py"), str(ROOT / "build/pebble-isle.dol"), *shlex.split(MATCHES[name][1]), "shots=0",
           "--video", "3", "--name", f"shot_{name}", "--timeout", "1500"]
    subprocess.run(cmd, cwd=ROOT, stdout=subprocess.DEVNULL)
    print(f"recorded {name}" if footage(name).exists() else f"{name}: no video, see build/test/shot_{name}/log.txt", flush=True)


def moved(name):
    log = footage(name).with_name("log.txt").read_text(errors="replace")
    got = re.search(r"digest=(\w+)", log)
    if not got or got[1] != MATCHES[name][2]:
        print(f"{name}: not the match its moments were chosen from (digest {got and got[1]}), choose them again with --sheet", flush=True)


def seconds(path):
    probe = ["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", str(path)]
    return float(subprocess.run(probe, capture_output=True, text=True, check=True).stdout)


def frame(name, at):
    cmd = ["ffmpeg", "-v", "error", "-ss", f"{at:.3f}", "-i", str(footage(name)), "-frames:v", "1", "-f", "image2pipe", "-c:v", "png", "-"]
    return Image.open(io.BytesIO(subprocess.run(cmd, capture_output=True, check=True).stdout)).convert("RGB")


def credit(name):
    exif = Image.Exif()
    exif[0x013B], exif[0x8298], exif[0x010E] = "Sunny Patel", "(c) 2026 Sunny Patel", f"Pebble Isle: {MATCHES[name][0]}"
    return exif


def cut(name):
    im = frame(name, SHOTS[name]).resize((1280, 720), Image.LANCZOS)
    im = ImageEnhance.Color(ImageEnhance.Contrast(im).enhance(1.03)).enhance(1.06)
    im.save(OUT / f"{name}.jpg", quality=88, optimize=True, exif=credit(name))
    print(f"docs/assets/shots/{name}.jpg")


def sheet(name, every, cols=4):
    n = int(seconds(footage(name)) / every)
    im = Image.new("RGB", (cols * 640, (n + cols - 1) // cols * 360))
    with ThreadPoolExecutor(6) as ex:
        frames = list(ex.map(lambda i: frame(name, i * every).resize((640, 360), Image.LANCZOS), range(n)))
    for i, c in enumerate(frames):
        ImageDraw.Draw(c).text((8, 6), f"{i * every:.1f}", fill="white", stroke_width=2, stroke_fill="black", font_size=22)
        im.paste(c, (i % cols * 640, i // cols * 360))
    p = footage(name).with_name("sheet.jpg")
    im.save(p, quality=85)
    print(p)


def run(doc, table, cut, jobs=1):
    ap = argparse.ArgumentParser(description=doc, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("names", nargs="*", metavar="name", help=", ".join(table))
    ap.add_argument("--fresh", action="store_true", help="record again even if there is footage")
    ap.add_argument("--sheet", action="store_true", help="write a contact sheet instead of cutting")
    ap.add_argument("--every", type=float, default=4.0, metavar="S", help="seconds between the frames of a contact sheet")
    a = ap.parse_args()
    unknown = set(a.names) - set(table)
    if unknown:
        ap.error(f"no such name: {', '.join(sorted(unknown))}")
    names = a.names or list(table)
    with ThreadPoolExecutor(2) as ex:
        list(ex.map(record, [n for n in names if a.fresh or not footage(n).exists()]))
    names = [n for n in names if footage(n).exists()]
    for n in names:
        moved(n)
    with ThreadPoolExecutor(jobs) as ex:
        list(ex.map((lambda n: sheet(n, a.every)) if a.sheet else cut, names))


if __name__ == "__main__":
    run(__doc__, SHOTS, cut)
