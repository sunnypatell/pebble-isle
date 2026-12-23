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
    "pop": -7, "splat": -3, "throw": -7, "hit": -2.5, "boing": -5, "splash": -3, "dash": -7, "bump": -4,
    "coin": -5, "combo": -4, "ring": -4, "boost": -4, "fall": -5, "step": -13, "jump": -9, "land": -8,
    "break": -6, "wind": -9, "voice_yay": -4, "voice_oof": -5, "voice_huh": -5, "voice_hmm": -6,
    # pass 2: ui texture sits under everything, steps are felt more than heard, world one-shots
    # are measured dry here and then placed by the ambience director's event gains
    "ui_whoosh": -14, "ui_slide": -18, "ui_carousel": -14, "ui_type": -15, "ui_toast": -9, "ui_confirm": -5,
    "foot_sand": -15, "foot_wood": -14, "foot_stone": -15, "foot_grass": -16, "foot_water": -13,
    "gull": -8, "wave_lap": -9, "foghorn": -7, "bell": -8, "splash_small": -8, "rustle": -10,
    "amb_murmur": -12, "amb_cricket": -14, "amb_laugh": -10, "amb_creak": -10, "amb_clink": -11, "amb_knock": -10,
    "cannon": -1.5, "skip": -11, "splinter": -5, "hull_scrape": -10, "amb_halyard": -12,
    "stone_clank": -8, "mine_blast": -5, "arm_beep": -7, "motor_loop": -12, "sting": -6,
    "clack": -7, "rail_ting": -9, "goal_horn": -1, "thunk": -14, "plant": -15, "lunge": -14, "gasp": -9, "applause": -8,
    "drum_centre": -3, "drum_rim": -3.5, "clap": -8, "amb_crackle": -12,
    "paddle": -10, "raft_rock": -4, "gate_chime": -4,
    "cast_whoosh": -9, "line_zip": -9.5, "reel_click": -12, "strike_splash": -5, "fish_flop": -11, "plop": -10,
    "rod_creak": -6, "line_snap": -5, "sand_thud": -11.5, "sand_roll": -5, "tape": -10,
}
AMB_LUFS = -28.0   # mean ambience level: ~12 lu under the music, it frames the mix and never competes
MIX = ROOT / "src" / "core" / "audio_mix.c"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--apply", action="store_true")
    a = ap.parse_args()
    rep = json.loads(REPORT.read_text())
    score = SCORE.read_text(encoding="utf-8")
    for m in rep["music"]:
        delta = MUSIC_LUFS - m["lufs"]
        pat = re.compile(r'(\{\s*\n?\s*"%s", "\w+", [\d.]+f, [\d.]+f?, [\d.]+f?, )([\d.]+)f' % m["name"])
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
        enum = ("AMBX_" + s["name"][4:].upper()) if s["name"].startswith("amb_") else "SFX_" + s["name"].upper()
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
    mix = MIX.read_text(encoding="utf-8")
    if rep.get("ambience"):
        al = sum(r["lufs"] for r in rep["ambience"]) / len(rep["ambience"])
        hit = re.search(r"#define AMB_GAIN ([\d.]+)f", mix)
        old = float(hit.group(1))
        new = old * 10 ** ((AMB_LUFS - al) / 20)
        print(f"ambience mean {al:6.1f} LUFS -> AMB_GAIN {old:.3f} -> {new:.3f}")
        mix = mix[:hit.start(1)] + f"{new:.3f}" + mix[hit.end(1):]
    if a.apply:
        SCORE.write_text(score, encoding="utf-8", newline="\n")
        SFX.write_text(sfx, encoding="utf-8", newline="\n")
        MIX.write_text(mix, encoding="utf-8", newline="\n")
        print("applied")


if __name__ == "__main__":
    main()
