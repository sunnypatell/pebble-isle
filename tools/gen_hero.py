#!/usr/bin/env python3
"""renders docs/assets/hero.svg, the animated readme hero / social preview.

text is converted to fredoka outlines with fonttools so github's image proxy
renders it identically everywhere (svg images can't load web fonts).
  pip install fonttools && python tools/gen_hero.py
"""
from pathlib import Path
from fontTools.ttLib import TTFont
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen
from fontTools.varLib.instancer import instantiateVariableFont

ROOT = Path(__file__).resolve().parent.parent
W, H = 1280, 640


class Font:
    def __init__(self, weight):
        f = TTFont(ROOT / "assets/fonts/Fredoka.ttf")
        self.f = instantiateVariableFont(f, {"wght": weight, "wdth": 100})
        self.gs = self.f.getGlyphSet()
        self.cmap = self.f.getBestCmap()
        self.upm = self.f["head"].unitsPerEm

    def width(self, text, size):
        return sum(self.gs[self.cmap[ord(c)]].width for c in text) * size / self.upm

    def path(self, text, size, cx, baseline):
        k = size / self.upm
        x = cx - self.width(text, size) / 2
        pen = SVGPathPen(self.gs)
        for c in text:
            g = self.gs[self.cmap[ord(c)]]
            g.draw(TransformPen(pen, (k, 0, 0, -k, x, baseline)))
            x += g.width * k
        return pen.getCommands()


def wave(y, amp, period, color, cls, opacity=1.0):
    d = [f"M0 {y}"]
    x = 0
    while x < W + period * 2:
        d.append(f"q{period / 4} {-amp} {period / 2} 0 t{period / 2} 0")
        x += period
    d.append(f"V{H} H0 Z")
    return f'<path class="{cls}" d="{" ".join(d)}" fill="{color}" opacity="{opacity}"/>'


def cloud(x, y, s, cls, delay):
    parts = [(0, 0, 34), (34, -14, 40), (74, -4, 34), (104, 6, 24), (-28, 8, 22)]
    circles = "".join(f'<circle cx="{x + dx * s:.1f}" cy="{y + dy * s:.1f}" r="{r * s:.1f}"/>' for dx, dy, r in parts)
    base = f'<rect x="{x - 40 * s:.1f}" y="{y + 4 * s:.1f}" width="{170 * s:.1f}" height="{26 * s:.1f}" rx="{13 * s:.1f}"/>'
    return f'<g class="{cls}" style="animation-delay:{delay}s" fill="#fff" opacity=".92">{circles}{base}</g>'


def peb(x, y, outfit, outfit_dark, skin, skin_dark, accessory, delay, wave_hand=False, cheer=False):
    """an original peb: egg body, big round head, floating mitten hands"""
    hx, hy = x, y - 92
    eyes = "".join(
        f'<ellipse cx="{hx + dx}" cy="{hy - 2}" rx="4.6" ry="7.2" fill="#272a3c"/>'
        f'<circle cx="{hx + dx + 1.6}" cy="{hy - 5}" r="1.9" fill="#fff"/>' for dx in (-11, 11))
    blush = "".join(f'<ellipse cx="{hx + dx}" cy="{hy + 10}" rx="6.5" ry="3.6" fill="#ff7f8e" opacity=".55"/>' for dx in (-19, 19))
    mouth = (f'<path d="M{hx - 8} {hy + 9} Q{hx} {hy + 21} {hx + 8} {hy + 9} Z" fill="#272a3c"/>'
             f'<path d="M{hx - 4} {hy + 15} Q{hx} {hy + 19} {hx + 4} {hy + 15} Z" fill="#ff6f7f"/>') if cheer else \
            f'<path d="M{hx - 7} {hy + 10} Q{hx} {hy + 17} {hx + 7} {hy + 10}" stroke="#272a3c" stroke-width="3.2" fill="none" stroke-linecap="round"/>'
    acc = ""
    if accessory == "cap":
        acc = (f'<path d="M{hx - 28} {hy - 15} A28 24 0 0 1 {hx + 28} {hy - 15} Z" fill="{outfit}" stroke="{outfit_dark}" stroke-width="3"/>'
               f'<path d="M{hx + 6} {hy - 17} q24 -5 34 4 q-13 4 -34 2 Z" fill="{outfit_dark}"/>'
               f'<circle cx="{hx}" cy="{hy - 38}" r="3.5" fill="{outfit_dark}"/>')
    elif accessory == "bow":
        acc = (f'<path d="M{hx + 6} {hy - 28} l18 -12 l2 22 Z M{hx + 6} {hy - 28} l-14 -14 l-6 18 Z" fill="#ff6fae" stroke="#c43c7c" stroke-width="2.5" stroke-linejoin="round"/>'
               f'<circle cx="{hx + 6}" cy="{hy - 28}" r="5" fill="#ff8cc0" stroke="#c43c7c" stroke-width="2.5"/>')
    elif accessory == "spiky":
        acc = (f'<path d="M{hx - 28} {hy - 10} l4 -16 l8 8 l5 -18 l9 12 l6 -16 l7 15 l8 -10 l3 16 Q{hx} {hy - 30} {hx - 28} {hy - 10} Z" '
               f'fill="#5a3a22" stroke="#3b2414" stroke-width="2.5" stroke-linejoin="round"/>')
    elif accessory == "beanie":
        acc = (f'<path d="M{hx - 28} {hy - 18} A28 25 0 0 1 {hx + 28} {hy - 18} Z" fill="{outfit}" stroke="{outfit_dark}" stroke-width="3"/>'
               f'<rect x="{hx - 30}" y="{hy - 24}" width="60" height="10" rx="5" fill="#fff" stroke="{outfit_dark}" stroke-width="2.5"/>'
               f'<circle cx="{hx}" cy="{hy - 46}" r="7" fill="#fff" stroke="{outfit_dark}" stroke-width="2.5"/>')
    hand_l = f'<circle cx="{x - 34}" cy="{y - 44}" r="8.5" fill="{skin}" stroke="{skin_dark}" stroke-width="2.5"/>'
    if wave_hand:
        hand_r = (f'<g class="wave-hand" style="transform-origin:{x + 30}px {y - 44}px">'
                  f'<circle cx="{x + 44}" cy="{y - 62}" r="8.5" fill="{skin}" stroke="{skin_dark}" stroke-width="2.5"/>'
                  f'<path d="M{x + 56} {y - 76} q8 8 2 18 M{x + 62} {y - 82} q12 12 3 27" stroke="#ffffff" stroke-width="3" fill="none" stroke-linecap="round" opacity=".9"/></g>')
    elif cheer:
        hand_l = (f'<circle cx="{x - 38}" cy="{y - 56}" r="8.5" fill="{skin}" stroke="{skin_dark}" stroke-width="2.5"/>'
                  f'<path d="M{x - 52} {y - 70} l-7 -6 M{x - 48} {y - 76} l-3 -9 M{x - 56} {y - 62} l-9 -2" stroke="#fff" stroke-width="3" stroke-linecap="round"/>')
        hand_r = (f'<circle cx="{x + 38}" cy="{y - 56}" r="8.5" fill="{skin}" stroke="{skin_dark}" stroke-width="2.5"/>'
                  f'<path d="M{x + 52} {y - 70} l7 -6 M{x + 48} {y - 76} l3 -9 M{x + 56} {y - 62} l9 -2" stroke="#fff" stroke-width="3" stroke-linecap="round"/>')
    else:
        hand_r = f'<circle cx="{x + 34}" cy="{y - 44}" r="8.5" fill="{skin}" stroke="{skin_dark}" stroke-width="2.5"/>'
    return f'''<g>
  <ellipse cx="{x}" cy="{y + 2}" rx="30" ry="7" fill="#7a5a2a" opacity=".18"/>
  <g class="bob" style="animation-delay:{delay}s">
    <ellipse cx="{x - 11}" cy="{y - 4}" rx="10" ry="6.5" fill="{outfit_dark}"/>
    <ellipse cx="{x + 11}" cy="{y - 4}" rx="10" ry="6.5" fill="{outfit_dark}"/>
    <ellipse cx="{x}" cy="{y - 36}" rx="25" ry="29" fill="{outfit}" stroke="{outfit_dark}" stroke-width="3"/>
    <ellipse cx="{x - 7}" cy="{y - 46}" rx="9" ry="12" fill="#fff" opacity=".22"/>
    {hand_l}{hand_r}
    <circle cx="{hx}" cy="{hy}" r="31" fill="{skin}" stroke="{skin_dark}" stroke-width="3"/>
    <ellipse cx="{hx - 10}" cy="{hy - 14}" rx="10" ry="6" fill="#fff" opacity=".35"/>
    {eyes}{blush}{mouth}{acc}
  </g>
</g>'''


def palm(x, y, h, cls):
    fronds = "".join(
        f'<path d="M0 0 q{dx * 0.5} {dy - 18} {dx} {dy} q{-dx * 0.45} {-dy * 0.2 - 6} {-dx} {-dy} Z" fill="{c}" stroke="#2e8a3e" stroke-width="2" stroke-linejoin="round"/>'
        for dx, dy, c in [(-58, 18, "#4fbf5c"), (58, 16, "#4fbf5c"), (-40, -16, "#62cf6c"), (44, -18, "#62cf6c"), (4, -34, "#57c763"), (-66, 38, "#45b052"), (66, 40, "#45b052")])
    return (f'<g transform="translate({x} {y})">'
            f'<path d="M0 0 Q-8 {-h * 0.55} 10 {-h}" stroke="#a06d3c" stroke-width="12" fill="none" stroke-linecap="round"/>'
            f'<path d="M0 0 Q-8 {-h * 0.55} 10 {-h}" stroke="#c48c55" stroke-width="12" fill="none" stroke-linecap="round" stroke-dasharray="4 9"/>'
            f'<g transform="translate(10 {-h})"><g class="{cls}">{fronds}<circle cx="-4" cy="6" r="6" fill="#8a5a2a"/><circle cx="6" cy="8" r="6" fill="#7a4e22"/></g></g></g>')


def sparkle(x, y, s, delay):
    return (f'<path class="twinkle" style="animation-delay:{delay}s;transform-origin:{x}px {y}px" '
            f'd="M{x} {y - s} Q{x} {y} {x + s} {y} Q{x} {y} {x} {y + s} Q{x} {y} {x - s} {y} Q{x} {y} {x} {y - s} Z" fill="#fff"/>')


def main():
    bold, medium = Font(700), Font(500)
    title = bold.path("Pebble Isle", 150, 640, 236)
    sub_text = "Five pointer party games for Wii homebrew  ·  1–4 players"
    sub = medium.path(sub_text, 30, 640, 306)
    sub_w = medium.width(sub_text, 30)

    svg = f'''<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" role="img" aria-labelledby="t d">
<title id="t">Pebble Isle</title>
<desc id="d">Pebble Isle: five pointer party games for Wii homebrew, for 1 to 4 players. Four round characters called Pebs wave from a beach next to a small island with palm trees and a lighthouse.</desc>
<defs>
  <linearGradient id="sky" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#3f97ea"/><stop offset=".55" stop-color="#8fd0ff"/><stop offset="1" stop-color="#dff4ff"/></linearGradient>
  <linearGradient id="sea" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#3fc1e0"/><stop offset="1" stop-color="#1667a8"/></linearGradient>
  <linearGradient id="titlefill" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff38a"/><stop offset=".6" stop-color="#ffd23f"/><stop offset="1" stop-color="#ffab2e"/></linearGradient>
  <radialGradient id="sunglow"><stop offset="0" stop-color="#fffbe0" stop-opacity="1"/><stop offset=".35" stop-color="#fff3b0" stop-opacity=".9"/><stop offset="1" stop-color="#fff3b0" stop-opacity="0"/></radialGradient>
  <linearGradient id="beam" x1="1" y1="0" x2="0" y2="0"><stop offset="0" stop-color="#fff6c2" stop-opacity=".85"/><stop offset="1" stop-color="#fff6c2" stop-opacity="0"/></linearGradient>
  <path id="title" d="{title}"/>
  <clipPath id="frame"><rect width="{W}" height="{H}" rx="28"/></clipPath>
</defs>
<style>
  .cloud {{ animation: drift 70s linear infinite; }}
  .cloud.slow {{ animation-duration: 110s; }}
  @keyframes drift {{ from {{ transform: translateX(-260px); }} to {{ transform: translateX({W + 260}px); }} }}
  .w1 {{ animation: wave 7s linear infinite; }} .w2 {{ animation: wave 11s linear infinite reverse; }} .w3 {{ animation: wave 5s linear infinite; }}
  @keyframes wave {{ to {{ transform: translateX(-160px); }} }}
  .bob {{ animation: bob 1.6s ease-in-out infinite; }}
  @keyframes bob {{ 0%, 100% {{ transform: translateY(0); }} 50% {{ transform: translateY(-9px); }} }}
  .wave-hand {{ animation: hand .5s ease-in-out infinite alternate; }}
  @keyframes hand {{ from {{ transform: rotate(-10deg); }} to {{ transform: rotate(14deg); }} }}
  .sway {{ animation: sway 3.2s ease-in-out infinite alternate; transform-origin: 0 0; }}
  @keyframes sway {{ from {{ transform: rotate(-4deg); }} to {{ transform: rotate(4deg); }} }}
  .sun {{ animation: pulse 4s ease-in-out infinite; transform-box: fill-box; transform-origin: center; }}
  @keyframes pulse {{ 50% {{ transform: scale(1.08); }} }}
  .beam {{ animation: beam 3s ease-in-out infinite; transform-origin: 1146px 300px; }}
  @keyframes beam {{ 0%, 100% {{ opacity: .15; transform: rotate(-6deg); }} 50% {{ opacity: .9; transform: rotate(5deg); }} }}
  .title {{ animation: float 3.6s ease-in-out infinite; }}
  @keyframes float {{ 50% {{ transform: translateY(-6px); }} }}
  .twinkle {{ animation: twinkle 2.4s ease-in-out infinite; }}
  @keyframes twinkle {{ 0%, 100% {{ transform: scale(.2); opacity: 0; }} 40%, 60% {{ transform: scale(1); opacity: 1; }} }}
  .foam {{ animation: foam 6s linear infinite; }}
  @keyframes foam {{ to {{ stroke-dashoffset: -120; }} }}
  @media (prefers-reduced-motion: reduce) {{ * {{ animation: none !important; }} }}
</style>
<g clip-path="url(#frame)">
  <rect width="{W}" height="{H}" fill="url(#sky)"/>
  <circle class="sun" cx="1110" cy="96" r="120" fill="url(#sunglow)"/>
  <circle cx="1110" cy="96" r="44" fill="#fffbe6"/>
  {cloud(120, 96, 1.0, "cloud", -18)}
  {cloud(700, 70, 0.8, "cloud slow", -70)}
  {cloud(380, 150, 0.6, "cloud", -52)}
  {cloud(980, 190, 0.7, "cloud slow", -20)}

  <rect y="414" width="{W}" height="{H - 414}" fill="url(#sea)"/>
  <rect y="414" width="{W}" height="3" fill="#fff" opacity=".55"/>
  {wave(440, 5, 160, "#5fd0ea", "w2", .55)}
  {wave(470, 6, 160, "#2fa6d6", "w1", .6)}

  <path class="beam" d="M1146 300 L820 250 L820 350 Z" fill="url(#beam)"/>
  <ellipse class="foam" cx="1040" cy="448" rx="258" ry="54" fill="none" stroke="#fff" stroke-width="4" stroke-linecap="round" stroke-dasharray="70 16 22 16" opacity=".55"/>
  <ellipse cx="1040" cy="446" rx="248" ry="50" fill="none" stroke="#e9fbff" stroke-width="7" opacity=".6"/>
  <ellipse cx="1040" cy="444" rx="240" ry="46" fill="#f4deaa" stroke="#e2c487" stroke-width="3"/>
  <path d="M850 444 C895 352, 1000 330, 1066 334 C1130 338, 1196 380, 1234 444 Z" fill="#6ec45c" stroke="#4fa047" stroke-width="3"/>
  <path d="M880 444 C930 392, 1010 380, 1070 384 C1130 388, 1180 410, 1206 444 Z" fill="#7fd06a" opacity=".7"/>
  <g>
    <path d="M1128 400 L1134 312 L1158 312 L1164 400 Z" fill="#fbfbff" stroke="#c9ccd8" stroke-width="3"/>
    <path d="M1131 370 L1161 370 L1162 386 L1130 386 Z M1133 338 L1159 338 L1160 352 L1132 352 Z" fill="#ff5e57"/>
    <rect x="1130" y="292" width="32" height="22" rx="4" fill="#ffe27a" stroke="#c99a2a" stroke-width="3"/>
    <path d="M1124 294 L1146 270 L1168 294 Z" fill="#ff5e57" stroke="#c23d38" stroke-width="3" stroke-linejoin="round"/>
  </g>
  <g>
    <rect x="976" y="388" width="48" height="34" rx="4" fill="#e2a86b" stroke="#a8713c" stroke-width="3"/>
    <rect x="992" y="400" width="14" height="22" rx="3" fill="#8a5a2a"/>
    <path d="M966 392 L1000 360 L1034 392 Z" fill="#f2c45c" stroke="#c28f2a" stroke-width="3" stroke-linejoin="round"/>
  </g>
  {palm(930, 432, 110, "sway")}
  {palm(1196, 436, 86, "sway")}

  {wave(520, 7, 160, "#1f86c4", "w3", .55)}
  {sparkle(760, 470, 7, -0.3)}{sparkle(640, 452, 5, -1.4)}{sparkle(870, 520, 6, -2.0)}{sparkle(700, 560, 5, -0.9)}
  <path d="M0 548 C220 520 470 540 780 {H} L0 {H} Z" fill="#f7e4b5"/>
  <path d="M0 548 C220 520 470 540 780 {H}" fill="none" stroke="#fff" stroke-width="6" opacity=".7"/>
  <path d="M0 566 C210 542 440 560 700 {H}" fill="none" stroke="#e8cd92" stroke-width="3" opacity=".8"/>

  {peb(120, 606, "#ff5e57", "#c23d38", "#ffe0c4", "#d9a47c", "cap", 0.0, wave_hand=True)}
  {peb(250, 618, "#409cff", "#1f5fb4", "#d6a078", "#a8734d", "spiky", -0.4, cheer=True)}
  {peb(380, 622, "#ffc429", "#c48800", "#fff0e0", "#d9b08f", "bow", -0.8)}
  {peb(510, 630, "#3ad180", "#1b8a4e", "#9c6a48", "#6e4630", "beanie", -1.2, wave_hand=True)}

  <g class="title">
    <use href="#title" transform="translate(0 9)" fill="#17336b" stroke="#17336b" stroke-width="16" stroke-linejoin="round"/>
    <use href="#title" fill="url(#titlefill)" stroke="#d9572b" stroke-width="16" stroke-linejoin="round" paint-order="stroke"/>
  </g>
  {sparkle(300, 110, 16, 0)}{sparkle(990, 132, 12, -1.1)}{sparkle(214, 244, 10, -0.6)}{sparkle(1052, 238, 14, -1.7)}
  <rect x="{640 - sub_w / 2 - 26:.1f}" y="274" width="{sub_w + 52:.1f}" height="46" rx="23" fill="#0f2a5a" opacity=".42"/>
  <path d="{sub}" fill="#fff"/>
</g>
</svg>
'''
    out = ROOT / "docs/assets/hero.svg"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(svg, encoding="utf-8", newline="\n")
    print(f"wrote {out} ({len(svg) // 1024} KB)")


if __name__ == "__main__":
    main()
