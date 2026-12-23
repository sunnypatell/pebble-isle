#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
"""gameplay clips, each one a stretch of a real match, whole frames only.

  python tools/clips.py --fresh        record everything again, then cut every clip
  python tools/clips.py reel paint     cut these two again
  python tools/clips.py --sheet reel   a contact sheet with times, for choosing the moments

two cuts of each: a short silent loop for docs/GAMEPLAY.md (docs/assets/clips/<name>.webp) and a
longer one with the game's own sound for the github release (build/clips/<name>.mp4).
"""
import io
import subprocess
from concurrent.futures import ThreadPoolExecutor
from PIL import Image
from gallery import MATCHES, ROOT, credit, footage, run, seconds

LOOPS = ROOT / "docs/assets/clips"
LONGS = ROOT / "build/clips"
LOOP_RATE = 287_000                      # bytes a second: thirteen loops of 5 seconds load as one page of 19 mb
LONG_MAX = 9_800_000
SIZE = (720, 405)
CLOSE = 0.4                              # seconds at the end of a loop that dissolve into what came before its start

# clip: (first second, length) of the loop, then of the longer cut
CLIPS = {
    "paint": ((68.02, 5.0), (59.92, 25.3)),
    "bumper": ((102.3, 5.0), (84.0, 25.0)),
    "glide": ((52.0, 4.6), (43.0, 25.0)),
    "rapids": ((22.8, 5.0), (10.0, 28.0)),
    "beat": ((34.09, 5.14), (28.04, 26.0)),
    "toss": ((53.9, 5.0), (40.0, 24.6)),
    "puck": ((40.2, 5.0), (35.0, 25.0)),
    "skiff": ((37.73, 5.0), (27.78, 21.0)),
    "bocce": ((88.6, 5.0), (76.5, 25.5)),
    "reel": ((42.0, 4.8), (31.0, 28.0)),
    "spot": ((84.07, 5.0), (71.17, 25.0)),
    "studio": ((23.4, 6.5), (11.6, 29.6)),
    "credits": ((16.1, 5.2), (1.9, 23.6)),
}


def ffmpeg(*args, **kw):
    return subprocess.run(["ffmpeg", "-y", "-v", "error", *map(str, args)], check=True, **kw).stdout


def loop(name):
    (at, secs), _ = CLIPS[name]
    w, h = SIZE
    limit = LOOP_RATE * secs

    def frames(ms):
        near = round(CLOSE * 1000 / ms)
        raw = ffmpeg("-ss", at - near * ms / 1000, "-t", secs + near * ms / 1000, "-i", footage(name), "-vf",
                     f"fps=1000/{ms},scale={w}:{h}:flags=lanczos", "-f", "rawvideo", "-pix_fmt", "rgb24", "-", capture_output=True)
        ims = [Image.frombytes("RGB", SIZE, raw[i:i + w * h * 3]) for i in range(0, len(raw), w * h * 3)]
        lead, ims = ims[:near], ims[near:]
        # the last frame is then one step short of the first, so the clip has no visible seam
        return ims[:-near] + [Image.blend(a, b, (i + 1) / (near + 1)) for i, (a, b) in enumerate(zip(ims[-near:], lead))]

    def pack(ims, ms, quality):
        # whole frames (kmax=1): storing only what changed leaves stale blocks in skies and water
        out = io.BytesIO()
        ims[0].save(out, "WEBP", save_all=True, append_images=ims[1:], duration=ms, loop=0, quality=quality, method=4,
                    kmax=1, exif=credit(name))
        return out.getvalue()

    def guess(ims, quality):
        def size(im):
            out = io.BytesIO()
            im.save(out, "WEBP", quality=quality, method=4)
            return out.tell()

        # every frame is stored whole, so a few of them tell the size of all
        some = ims[::7]
        return sum(pool.map(size, some)) * len(ims) / len(some)

    # the smoothest rate that still looks clean, then the best quality that fits
    with ThreadPoolExecutor(6) as pool:
        for ms in (40, 50, 66):
            ims = frames(ms)
            if guess(ims, 45) <= limit:
                break
        lo, hi = 1, 90
        while hi - lo > 1:
            mid = (lo + hi) // 2
            lo, hi = (mid, hi) if guess(ims, mid) <= limit else (lo, mid)
    best = pack(ims, ms, lo)
    while len(best) > limit:
        lo -= 1
        best = pack(ims, ms, lo)
    (LOOPS / f"{name}.webp").write_bytes(best)
    print(f"docs/assets/clips/{name}.webp  {secs:g} s, {1000 / ms:.0f} fps, quality {lo}, {len(best) / 1e6:.2f} mb", flush=True)


def long(name):
    _, (at, secs) = CLIPS[name]
    raw, log, out = LONGS / f"{name}.raw.mp4", LONGS / name, LONGS / f"{name}.mp4"
    source = ["-ss", at, "-t", secs, "-i", footage(name)]
    # the recording carries sd colour, players expect hd colour at this size
    picture = ["-vf", "fps=60000/1001,scale=1920:1080:flags=lanczos:in_color_matrix=bt601:out_color_matrix=bt709,"
               "setparams=color_primaries=bt709:color_trc=bt709:colorspace=bt709,format=yuv420p,"
               f"fade=in:d=0.25,fade=out:st={secs - 0.5}:d=0.5", "-c:v", "libx264", "-preset", "slow"]
    sound = ["-af", f"afade=in:d=0.25,afade=out:st={secs - 0.6}:d=0.6", "-c:a", "aac", "-b:a", "160k", "-flags:a", "+bitexact"]
    # a quick pass at the quality that needs no limit; when that is far too big, it plans the limited one instead
    ffmpeg(*source, *picture, "-crf", 18, "-pass", 1, "-passlogfile", log, "-an", raw)
    if raw.stat().st_size < LONG_MAX * 1.2:
        ffmpeg(*source, *picture, "-crf", 18, *sound, raw)
    if raw.stat().st_size > LONG_MAX:
        rate = int(LONG_MAX * 8 * 0.985 / secs - 165_000)
        ffmpeg(*source, *picture, "-b:v", rate, "-pass", 2, "-passlogfile", log, *sound, raw)
    # copied once more so the file names its author and nothing else
    ffmpeg("-i", raw, "-c", "copy", "-map_metadata", -1, "-fflags", "+bitexact", "-bsf:v", "filter_units=remove_types=6",
           "-metadata", f"title=Pebble Isle: {MATCHES[name][0]}", "-metadata", "artist=Sunny Patel",
           "-metadata", "copyright=(c) 2026 Sunny Patel", "-movflags", "+faststart", out)
    for scrap in (raw, *LONGS.glob(f"{name}-0.log*")):
        scrap.unlink()
    print(f"build/clips/{name}.mp4  {seconds(out):.1f} s, {out.stat().st_size / 1e6:.2f} mb", flush=True)


def cut(name):
    LOOPS.mkdir(parents=True, exist_ok=True)
    LONGS.mkdir(parents=True, exist_ok=True)
    loop(name)
    long(name)


if __name__ == "__main__":
    run(__doc__, CLIPS, cut, jobs=3)
