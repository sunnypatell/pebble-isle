#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
"""full regression suite: builds the game and runs every scenario headless, in parallel.

  python tools/regress.py              # build + all scenarios
  python tools/regress.py --no-build   # reuse build/pebble-isle.dol
  python tools/regress.py -k paint     # only scenarios whose name contains "paint"

each scenario is a tools/dtest.py run on the hidden desktop; results land in build/test/reg_*.
exits non-zero if any scenario fails, times out, faults or blows the frame budget.
"""
import argparse
import concurrent.futures as cf
import os
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GAMES = ["paint", "bumper", "toss", "glide", "spot", "puck", "skiff", "beat", "bocce", "rapids", "reel"]
# test mii databases from tools/mii/mkdb.py; dtest checks each run against <db>.expect.json
MII_DBS = ["normal", "full", "hostile", "empty", "badcrc", "short", "long", "ff"]

# (name, autotest script, timeout seconds, extra dtest flags)
SCENARIOS = [
    ("gallery", ["mode=gallery"], 90, []),
    ("gallery_4x3", ["mode=gallery"], 90, ["--aspect", "4:3"]),
    ("splash", ["mode=splash"], 90, []),
    ("mtxstress", ["mode=mtxstress", "budget=off"], 150, []),
    ("savetest", ["mode=savetest"], 90, []),
    ("render", ["mode=render"], 240, []),
    ("world", ["mode=world"], 300, []),
    ("pebs", ["mode=pebs"], 300, []),
    ("studio", ["mode=studio"], 300, []),
    *[(f"{g}_4p", ["mode=game", f"game={g}", "players=4", "humans=1", "skill=1", "seed=3"], 420, []) for g in GAMES],
    *[(f"{g}_hard", ["mode=game", f"game={g}", "players=4", "humans=0", "skill=2", "seed=11"], 420, []) for g in GAMES],
    # same seed twice must give identical digests: catches uninitialised memory and timing dependence
    *[(f"{g}_det", ["mode=game", f"game={g}", "players=4", "humans=1", "seed=21"], 420, ["--repeat", "2"]) for g in GAMES],
    # a 4:3 set: every word must still sit inside the title-safe area
    *[(f"{g}_4x3", ["mode=game", f"game={g}", "players=4", "humans=1", "seed=5"], 420, ["--aspect", "4:3"]) for g in GAMES],
    # init, play, shutdown twice: the heap must return to the same level
    *[(f"{g}_leak", ["mode=game", f"game={g}", "players=4", "leakcheck=1", "max_frames=43200"], 600, []) for g in GAMES],
    # a pal console whose tv only takes 50 hz: same game speed, two steps on every fifth frame
    ("gallery_pal50", ["mode=gallery"], 90, ["--config", "Dolphin.Core.FallbackRegion=2", "--config", "SYSCONF.IPL.E60=False"]),
    ("toss_pal50", ["mode=game", "game=toss", "players=4", "humans=1", "seed=3"], 420,
     ["--config", "Dolphin.Core.FallbackRegion=2", "--config", "SYSCONF.IPL.E60=False"]),
    # the console's mii database through the real isfs path, from a normal one to hostile files
    *[(f"mii_{d}", ["mode=miitest"], 240, ["--mii-db", str(ROOT / f"build/mii/{d}.dat")]) for d in MII_DBS],
    ("mii_none", ["mode=miitest", "mii_status=missing", "mii_count=0"], 240, []),
    # the same databases brought on the sd card, the way a player with an exported file does it
    ("mii_card", ["mode=miitest", "mii_src=card"], 240, ["--mii-card", str(ROOT / "build/mii/normal.dat")]),
    ("mii_card_hostile", ["mode=miitest", "mii_src=card"], 240, ["--mii-card", str(ROOT / "build/mii/hostile.dat")]),
    ("mii_card_none", ["mode=miitest", "mii_src=card", "mii_status=missing", "mii_count=0"], 240, []),
    # consoles from every region and tv setting dolphin can play (pal 50 hz is above); miitest checks
    # what the game detected and imports kana names, the picture shows each video mode
    *[(f"mii_{n}", ["mode=miitest", *expect], 240, ["--mii-db", str(ROOT / "build/mii/normal.dat"),
                                                    *[x for c in cfg for x in ("--config", c)]])
      for n, expect, cfg in [
          ("ntscj", ["expect_region=jp", "expect_tv=ntsc"], ["Dolphin.Core.FallbackRegion=0", "SYSCONF.IPL.LNG=0"]),
          ("ntsck", ["expect_region=kr", "expect_tv=ntsc"], ["Dolphin.Core.FallbackRegion=4", "SYSCONF.IPL.LNG=9"]),
          ("pal50", ["expect_region=eu", "expect_tv=pal", "expect_hz=50"],
           ["Dolphin.Core.FallbackRegion=2", "SYSCONF.IPL.E60=False"]),
          ("eurgb60", ["expect_region=eu", "expect_tv=eurgb60", "expect_hz=60"],
           ["Dolphin.Core.FallbackRegion=2", "SYSCONF.IPL.E60=True"]),
          ("480i", ["expect_scan=i"], ["SYSCONF.IPL.PGS=False"]),
          ("480p", ["expect_scan=p"], ["SYSCONF.IPL.PGS=True"]),
          ("pal480p", ["expect_region=eu", "expect_tv=eurgb60", "expect_scan=p", "expect_hz=60"],
           ["Dolphin.Core.FallbackRegion=2", "SYSCONF.IPL.E60=False", "SYSCONF.IPL.PGS=True"]),
      ]],
    ("gallery_480i", ["mode=gallery"], 90, ["--config", "SYSCONF.IPL.PGS=False"]),
    ("flow", ["mode=flow", "max_frames=43200"], 1500, []),
    ("flow_4x3", ["mode=flow", "max_frames=43200"], 1500, ["--aspect", "4:3"]),
    ("flow_party", ["mode=flow", "party=1", "max_frames=43200"], 1500, []),
]


def run(name, script, timeout, flags):
    t0 = time.time()
    cmd = [sys.executable, str(ROOT / "tools/dtest.py"), str(ROOT / "build/pebble-isle.dol"), *script,
           "--name", f"reg_{name}", "--timeout", str(timeout), *flags]
    r = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    out = r.stdout + r.stderr
    status = "PASS" if r.returncode == 0 else ("TIMEOUT" if "(TIMEOUT)" in out else "FAIL")
    budget = re.search(r"] budget: (.*)", out)
    issues = [l.strip() for l in out.splitlines() if "EXPECT FAILED" in l or "CPU FAULT" in l or "DIGESTS DIFFER" in l][:4]
    return name, status, time.time() - t0, budget.group(1) if budget else "", issues


def git(*args):
    return subprocess.run(["git", *args], cwd=ROOT, capture_output=True, text=True).stdout.strip()


def build_cmd():
    if os.name != "nt":
        return ["bash", "tools/build.sh"]
    # on windows bash can be the one of wsl, so the same container is started without it
    image = re.search(r'IMAGE="([^"]+)"', (ROOT / "tools/build.sh").read_text()).group(1)
    return ["docker", "run", "--rm", "-e", f"SOURCE_DATE_EPOCH={git('log', '-1', '--format=%ct') or int(time.time())}",
            "-v", f"{ROOT}:/project", "-w", "/project", image, "make", "-j8", f"PI_GIT={git('rev-parse', '--short=7', 'HEAD') or 'dev'}"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--no-build", action="store_true")
    ap.add_argument("-k", default="", help="only scenarios whose name contains this (comma-separated: any of them)")
    ap.add_argument("-j", type=int, default=4, help="concurrent dolphin instances")
    a = ap.parse_args()

    if not a.no_build:
        b = subprocess.run(build_cmd(), cwd=ROOT, capture_output=True, text=True)
        if b.returncode != 0:
            print(b.stdout[-3000:] + b.stderr[-3000:])
            sys.exit("build failed")
    keys = [k for k in a.k.split(",") if k] or [""]
    picked = [s for s in SCENARIOS if any(k in s[0] for k in keys)]
    if any(s[0].startswith("mii_") for s in picked):
        subprocess.run([sys.executable, str(ROOT / "tools/mii/mkdb.py"), "--out", str(ROOT / "build/mii")], cwd=ROOT,
                       check=True, capture_output=True)
    results = []
    with cf.ThreadPoolExecutor(max_workers=a.j) as ex:
        for res in ex.map(lambda s: run(*s), picked):
            results.append(res)
            name, status, secs, budget, issues = res
            print(f"{status:7} {name:14} {secs:6.1f}s  {budget}")
            for i in issues:
                print(f"        {i}")
    failed = [r for r in results if r[1] != "PASS"]
    print(f"\n{len(results) - len(failed)}/{len(results)} passed")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
