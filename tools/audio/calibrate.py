#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
"""loudness calibration: reads build/audio/analysis/report.json (analyze.py) and moves the
song gains in audio_score.c and the sfx gains in audio_sfx.c toward their targets.

  python tools/audio/calibrate.py           # show the corrections
  python tools/audio/calibrate.py --apply   # write them (then re-render + re-analyze)

music: every track lands on MUSIC_LUFS so switching tracks never jumps in level.
sfx: momentary-max loudness relative to the music, per the design table below
(ui sits under the music, impacts and big moments sit on top of it).
"""
import argparse, json, re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REPORT = ROOT / "build" / "audio" / "analysis" / "report.json"
SCORE = ROOT / "src" / "core" / "audio_score.c"
SFX = ROOT / "src" / "core" / "audio_sfx.c"

MUSIC_LUFS = -16.0
SFX_REL = {
    "ui_move": -13, "ui_select": -5, "ui_back": -7, "ui_error": -7, "ui_toggle": -12,
    "count_beep": -3, "count_go": -1, "whistle": -1, "tick": -8, "timeup": 0, "fanfare": 1,
    "sparkle": -5, "cheer": -1, "aww": -3,
    "pop": -7, "splat": -3, "throw": -7, "hit": -2, "boing": -5, "splash": -3, "dash": -7, "bump": -4,
    "coin": -5, "combo": -4, "ring": -4, "boost": -4, "fall": -5, "step": -13, "jump": -9, "land": -8,
    "break": -6, "wind": -9, "voice_yay": -4, "voice_oof": -5, "voice_huh": -5, "voice_hmm": -6,
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--apply", action="store_true")
    a = ap.parse_args()
    rep = json.loads(REPORT.read_text())
    score = SCORE.read_text(encoding="utf-8")
    for m in rep["music"]:
        delta = MUSIC_LUFS - m["lufs"]
        pat = re.compile(r'(\{\s*\n?\s*"%s", [\d.]+f, [\d.]+f?, [\d.]+f?, )([\d.]+)f' % m["name"])
        hit = pat.search(score)
        if not hit:
            print(f"music {m['name']}: gain not found")
            continue
        old = float(hit.group(2))
        new = old * 10 ** (delta / 20)
        print(f"music {m['name']:<8} {m['lufs']:6.1f} LUFS -> gain {old:.3f} -> {new:.3f} ({delta:+.1f} dB)")
        score = score[:hit.start(2)] + f"{new:.3f}" + score[hit.end(2):]
    sfx = SFX.read_text(encoding="utf-8")
    mean = sum(m["lufs"] for m in rep["music"]) / len(rep["music"])
    for s in rep["sfx"]:
        want = SFX_REL.get(s["name"])
        if want is None:
            continue
        # sfx are measured against the pre-calibration music; aim at the calibrated level
        delta = (MUSIC_LUFS + want) - s["momentary_max"]
        enum = "SFX_" + s["name"].upper()
        pat = re.compile(r"(\[%s\]\s*= \{\w+,\s*\d+, )([\d.]+)f" % enum)
        hit = pat.search(sfx)
        if not hit:
            print(f"sfx {s['name']}: gain not found")
            continue
        old = float(hit.group(2))
        new = min(old * 10 ** (delta / 20), 1.6)
        print(f"sfx {s['name']:<11} {s['momentary_max']:6.1f} -> target {MUSIC_LUFS + want:6.1f}  gain {old:.3f} -> {new:.3f}")
        sfx = sfx[:hit.start(2)] + f"{new:.3f}" + sfx[hit.end(2):]
    print(f"(music mean before: {mean:.1f} LUFS)")
    if a.apply:
        SCORE.write_text(score, encoding="utf-8", newline="\n")
        SFX.write_text(sfx, encoding="utf-8", newline="\n")
        print("applied")


if __name__ == "__main__":
    main()
