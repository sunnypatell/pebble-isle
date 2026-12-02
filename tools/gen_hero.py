#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
"""renders docs/assets/hero.svg, the animated readme hero / social preview.

text is converted to barlow outlines with fonttools so github's image
proxy renders it identically everywhere (svg images can't load web fonts).
  pip install fonttools && python tools/gen_hero.py
"""
from pathlib import Path
from fontTools.ttLib import TTFont
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen

ROOT = Path(__file__).resolve().parent.parent
W, H = 1280, 640


class Font:
    def __init__(self, name):
        self.f = TTFont(ROOT / "assets/fonts" / name)
        self.gs = self.f.getGlyphSet()
        self.cmap = self.f.getBestCmap()
        self.upm = self.f["head"].unitsPerEm

    def width(self, text, size, track=0.0):
        return sum(self.gs[self.cmap[ord(c)]].width for c in text) * size / self.upm + track * (len(text) - 1)

    def path(self, text, size, cx, baseline, track=0.0):
        k = size / self.upm
        x = cx - self.width(text, size, track) / 2
        pen = SVGPathPen(self.gs)
        for c in text:
            g = self.gs[self.cmap[ord(c)]]
            g.draw(TransformPen(pen, (k, 0, 0, -k, x, baseline)))
            x += g.width * k + track
        return pen.getCommands()


def wave(y, amp, period, color, cls, opacity):
    d = [f"M0 {y}"]
    x = 0
    while x < W + period * 2:
        d.append(f"q{period / 4} {-amp} {period / 2} 0 t{period / 2} 0")
        x += period
    d.append(f"V{H} H0 Z")
    return f'<path class="{cls}" d="{" ".join(d)}" fill="{color}" opacity="{opacity}"/>'


def cloud(x, y, s, cls, delay, op):
    parts = [(0, 0, 30), (32, -12, 36), (70, -4, 30), (98, 4, 20), (-24, 6, 18)]
    c = "".join(f'<circle cx="{x + dx * s:.1f}" cy="{y + dy * s:.1f}" r="{r * s:.1f}"/>' for dx, dy, r in parts)
    base = f'<rect x="{x - 36 * s:.1f}" y="{y + 2 * s:.1f}" width="{150 * s:.1f}" height="{22 * s:.1f}" rx="{11 * s:.1f}"/>'
    return f'<g class="{cls}" style="animation-delay:{delay}s" fill="#fff" opacity="{op}">{c}{base}</g>'


def palm(x, y, h, lean, s=1.0):
    fr = [(-54, 14), (52, 12), (-34, -14), (40, -16), (4, -28), (-60, 32), (62, 34)]
    fronds = "".join(
        f'<path d="M0 0 q{dx * .5 * s} {(dy - 16) * s} {dx * s} {dy * s} q{-dx * .42 * s} {(-dy * .2 - 5) * s} {-dx * s} {-dy * s} Z"/>'
        for dx, dy in fr)
    return (f'<g transform="translate({x} {y})">'
            f'<path d="M0 0 Q{lean * .3} {-h * .55} {lean} {-h}" stroke="#7b5a3c" stroke-width="{7 * s}" fill="none" stroke-linecap="round"/>'
            f'<g transform="translate({lean} {-h})"><g class="sway" fill="#4f8a3e">{fronds}</g></g></g>')


def main():
    bold, medium = Font("BarlowCondensed-BoldItalic.ttf"), Font("Barlow-SemiBold.ttf")
    title = bold.path("Pebble Isle", 150, 640, 222, track=1)
    tag = medium.path("PARTY GAMES FOR WII HOMEBREW", 22, 640, 276, track=6)
    chips = ["5 minigames", "1–4 players", "Wii Remote"]
    chip_paths, chip_rects = [], []
    widths = [medium.width(t, 19) + 40 for t in chips]
    total = sum(widths) + 14 * (len(chips) - 1)
    x = 640 - total / 2
    for t, w in zip(chips, widths):
        chip_rects.append(f'<rect x="{x:.1f}" y="300" width="{w:.1f}" height="36" rx="18" fill="#ffffff" fill-opacity=".16" stroke="#ffffff" stroke-opacity=".45" stroke-width="1.5"/>')
        chip_paths.append(medium.path(t, 19, x + w / 2, 324))
        x += w + 14

    svg = f'''<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" role="img" aria-labelledby="t d">
<title id="t">Pebble Isle</title>
<desc id="d">Pebble Isle: party games for Wii homebrew. A resort island with a lighthouse and palms sits in a calm sea at late afternoon while a glider passes through a ring and a sailboat drifts on the horizon.</desc>
<defs>
  <linearGradient id="sky" x1="0" y1="0" x2="0" y2="1">
    <stop offset="0" stop-color="#1f6fbf"/><stop offset=".45" stop-color="#5aa6e0"/><stop offset=".78" stop-color="#b9dcf2"/><stop offset="1" stop-color="#f6e7c9"/>
  </linearGradient>
  <linearGradient id="sea" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#3aa9c8"/><stop offset=".35" stop-color="#1e83b3"/><stop offset="1" stop-color="#0b4f82"/></linearGradient>
  <radialGradient id="sun"><stop offset="0" stop-color="#fffdf2"/><stop offset=".22" stop-color="#fff1c8" stop-opacity=".95"/><stop offset="1" stop-color="#ffe3a3" stop-opacity="0"/></radialGradient>
  <linearGradient id="glint" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff4d6" stop-opacity=".7"/><stop offset="1" stop-color="#fff4d6" stop-opacity="0"/></linearGradient>
  <linearGradient id="hill" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#86c06a"/><stop offset="1" stop-color="#5a9a48"/></linearGradient>
  <linearGradient id="beam" x1="1" y1="0" x2="0" y2="0"><stop offset="0" stop-color="#fff3c4" stop-opacity=".7"/><stop offset="1" stop-color="#fff3c4" stop-opacity="0"/></linearGradient>
  <linearGradient id="beamR" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#fff3c4" stop-opacity=".7"/><stop offset="1" stop-color="#fff3c4" stop-opacity="0"/></linearGradient>
  <linearGradient id="vignette" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#0a2a55" stop-opacity=".28"/><stop offset=".4" stop-color="#0a2a55" stop-opacity="0"/></linearGradient>
  <filter id="shadow" x="-10%" y="-30%" width="120%" height="160%"><feDropShadow dx="0" dy="4" stdDeviation="6" flood-color="#06244d" flood-opacity=".35"/></filter>
  <path id="title" d="{title}"/>
  <clipPath id="frame"><rect width="{W}" height="{H}" rx="24"/></clipPath>
</defs>
<style>
  .cloud {{ animation: drift 120s linear infinite; }}
  .cloud.far {{ animation-duration: 190s; }}
  @keyframes drift {{ from {{ transform: translateX(-240px); }} to {{ transform: translateX({W + 240}px); }} }}
  .w1 {{ animation: wave 9s linear infinite; }} .w2 {{ animation: wave 14s linear infinite reverse; }}
  @keyframes wave {{ to {{ transform: translateX(-200px); }} }}
  .sway {{ animation: sway 4s ease-in-out infinite alternate; transform-origin: 0 0; }}
  @keyframes sway {{ from {{ transform: rotate(-3deg); }} to {{ transform: rotate(3deg); }} }}
  .beam {{ animation: beam 5s ease-in-out infinite; transform-origin: 1032px 296px; }}
  @keyframes beam {{ 0%, 100% {{ opacity: .1; transform: rotate(-5deg); }} 50% {{ opacity: .75; transform: rotate(4deg); }} }}
  .glider {{ animation: glide 14s ease-in-out infinite; }}
  @keyframes glide {{ 0% {{ transform: translate(-40px, 10px) rotate(-3deg); }} 50% {{ transform: translate(40px, -12px) rotate(3deg); }} 100% {{ transform: translate(-40px, 10px) rotate(-3deg); }} }}
  .ring {{ animation: ring 3s ease-in-out infinite; }}
  @keyframes ring {{ 50% {{ opacity: .55; }} }}
  .sail {{ animation: sail 40s linear infinite alternate; }}
  @keyframes sail {{ from {{ transform: translateX(0); }} to {{ transform: translateX(120px); }} }}
  .glints {{ animation: glints 3.2s ease-in-out infinite; }}
  .streaks {{ animation: streaks 18s linear infinite alternate; }}
  @keyframes streaks {{ to {{ transform: translateX(60px); }} }}
  @keyframes glints {{ 50% {{ opacity: .45; }} }}
  @media (prefers-reduced-motion: reduce) {{ * {{ animation: none !important; }} }}
</style>
<g clip-path="url(#frame)">
  <rect width="{W}" height="{H}" fill="url(#sky)"/>
  <circle cx="1150" cy="342" r="190" fill="url(#sun)"/>
  <circle cx="1150" cy="342" r="34" fill="#fffaf0"/>
  {cloud(160, 58, .85, "cloud", -30, .85)}
  {cloud(760, 46, .65, "cloud far", -120, .7)}
  {cloud(470, 80, .45, "cloud far", -60, .55)}
  {cloud(1000, 74, .5, "cloud", -80, .65)}

  <g transform="translate(-160 74)"><g class="glider" style="transform-origin:300px 200px">
    <ellipse class="ring" cx="355" cy="214" rx="20" ry="44" fill="none" stroke="#ffd66b" stroke-width="6" opacity=".9"/>
    <path d="M296 206 L338 190 L380 206 L338 200 Z" fill="#ffffff" stroke="#d7e3ef" stroke-width="1.5"/>
    <path d="M331 199 L345 199 L338 212 Z" fill="#ff6b5e"/>
    <line x1="338" y1="200" x2="338" y2="222" stroke="#2c3e57" stroke-width="2"/>
    <circle cx="338" cy="226" r="4.5" fill="#2c3e57"/>
  </g></g>

  <rect y="380" width="{W}" height="{H - 380}" fill="url(#sea)"/>
  <rect y="380" width="{W}" height="2" fill="#fff6dc" opacity=".8"/>
  <path class="glints" d="M1090 382 L1210 382 L1270 {H} L1030 {H} Z" fill="url(#glint)" opacity=".7"/>
  {wave(404, 3, 200, "#5cc2db", "w2", .35)}
  {wave(450, 5, 200, "#1b7fb0", "w1", .45)}
  <g class="streaks" stroke="#e9f8ff" stroke-linecap="round" fill="none">
    <path d="M60 498 H260 M420 512 H520 M700 530 H900" stroke-width="2" opacity=".22" stroke-dasharray="60 26"/>
    <path d="M120 560 H360 M560 574 H760 M980 590 H1060" stroke-width="2.5" opacity=".16" stroke-dasharray="80 34"/>
    <path d="M30 612 H230 M400 622 H640" stroke-width="3" opacity=".12" stroke-dasharray="90 40"/>
  </g>

  <g class="sail">
    <path d="M190 378 l26 0 l-4 6 l-18 0 Z" fill="#f4f7fb"/>
    <path d="M203 376 L203 340 L218 374 Z" fill="#ffffff"/>
    <path d="M201 376 L201 346 L190 374 Z" fill="#e8eef5"/>
  </g>

  <g transform="translate(96 6)">
  <path class="beam" d="M1032 296 L1420 248 L1420 344 Z" fill="url(#beamR)"/>
  <g>
    <path d="M700 392 C760 372 820 360 900 352 C960 346 1040 352 1120 372 C1160 382 1190 392 1210 400 Z" fill="#eadcb7"/>
    <path d="M736 386 C790 330 868 300 940 296 C1010 292 1080 320 1150 384 Z" fill="url(#hill)"/>
    <path d="M820 370 C860 340 900 330 940 330 C980 330 1020 344 1060 372 Z" fill="#9ccc80" opacity=".35"/>
    <path d="M1080 360 C1100 344 1128 348 1148 380 L1080 384 Z" fill="#8d979c"/>
    <path d="M1090 372 C1104 360 1122 362 1134 380 L1090 384 Z" fill="#a9b2b6"/>
    <path d="M1022 352 L1026 300 L1038 300 L1042 352 Z" fill="#f6f6f2"/>
    <path d="M1024 326 L1040 326 L1041 338 L1023 338 Z" fill="#d9534a"/>
    <rect x="1021" y="290" width="22" height="12" rx="2" fill="#ffe9a8"/>
    <path d="M1018 291 L1032 278 L1046 291 Z" fill="#c9473f"/>
    <rect x="900" y="344" width="30" height="16" rx="2" fill="#e9dcc4"/>
    <path d="M894 346 L915 332 L936 346 Z" fill="#b5794a"/>
    <path d="M700 394 L640 394" stroke="#8a6a4a" stroke-width="3"/>
    <path d="M652 394 L652 402 M676 394 L676 402" stroke="#7a5a3c" stroke-width="2"/>
  </g>
  {palm(820, 372, 58, 8, .9)}
  {palm(862, 360, 70, -6, 1.0)}
  {palm(1112, 374, 52, 6, .85)}
  <ellipse cx="955" cy="398" rx="270" ry="8" fill="#ffffff" opacity=".35"/>
  </g>

  <rect width="{W}" height="{H}" fill="url(#vignette)"/>

  <g filter="url(#shadow)">
    <use href="#title" fill="#ffffff"/>
  </g>
  <path d="{tag}" fill="#ffffff" fill-opacity=".9"/>
  {"".join(chip_rects)}
  {"".join(f'<path d="{p}" fill="#ffffff"/>' for p in chip_paths)}
</g>
</svg>
'''
    out = ROOT / "docs/assets/hero.svg"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(svg, encoding="utf-8", newline="\n")
    print(f"wrote {out} ({len(svg) // 1024} KB)")


if __name__ == "__main__":
    main()
