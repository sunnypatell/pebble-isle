#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
"""bakes the game's two typefaces into src/gen/font_*.c (atlases pre-tiled for gx, with mips, packed).

  ui:      Barlow SemiBold                 menus, body text, labels
  display: Barlow Condensed Bold Italic    scores, timers, titles
  big:     the display face once more      titles, countdowns and the logo: capitals, digits, its letters

ui and display are ia8: intensity = fill coverage, alpha = fill dilated by the outline radius.
text renders in two passes (outline from alpha, fill from intensity via a tev swap table) so
outlines never cover a neighbouring glyph's fill. big is i4 and holds the fill alone.
"""
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
EM = 64
LEVELS = 3
# ascii plus a few latin-1 extras (copyright, middle dot, degree, times) at indices 95..98
EXTRAS = [0xA9, 0xB7, 0xB0, 0xD7]
CHARS = [chr(c) for c in range(32, 127)] + [chr(c) for c in EXTRAS]
BIG_CHARS = set("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!'-.,&:?/+ " "Pebble Isle")
# tag, file, em, atlas size, outline radius (0: fill only), characters
FONTS = [
    ("ui", "Barlow-SemiBold.ttf", EM, (1024, 512), 4, None),
    ("display", "BarlowCondensed-BoldItalic.ttf", EM, (1024, 512), 5, None),
    ("big", "BarlowCondensed-BoldItalic.ttf", 216, (1024, 1024), 0, BIG_CHARS),
]


def dilate(mask, r):
    out = mask.copy()
    h, w = mask.shape
    for dy in range(-r, r + 1):
        for dx in range(-r, r + 1):
            d = (dx * dx + dy * dy) ** 0.5
            if d > r + 0.5:
                continue
            k = 1.0 if d <= r - 0.5 else (r + 0.5 - d)
            sh = np.zeros_like(mask)
            ys, yd = (slice(dy, h), slice(0, h - dy)) if dy >= 0 else (slice(0, h + dy), slice(-dy, h))
            xs, xd = (slice(dx, w), slice(0, w - dx)) if dx >= 0 else (slice(0, w + dx), slice(-dx, w))
            sh[ys, xs] = mask[yd, xd] * k
            out = np.maximum(out, sh)
    return out


def tile_ia8(i8, a8):
    h, w = i8.shape
    blocks = np.stack([a8, i8], axis=-1).reshape(h // 4, 4, w // 4, 4, 2).transpose(0, 2, 1, 3, 4)
    return blocks.astype(np.uint8).tobytes()


def tile_i4(i8):
    h, w = i8.shape
    q = np.minimum(15, (i8.astype(np.int32) + 8) // 17).reshape(h // 8, 8, w // 8, 8).transpose(0, 2, 1, 3).reshape(-1, 2)
    return (q[:, 0] << 4 | q[:, 1]).astype(np.uint8).tobytes()


def pack(src):
    """lz4 block format, greedy: an atlas is mostly empty, so it shrinks to an eighth and unpacks in a few milliseconds"""
    out, last, older, i, start = bytearray(), {}, {}, 0, 0

    def size(n):
        while n >= 255:
            out.append(255)
            n -= 255
        out.append(n)

    def put(length, back):
        lits = i - start
        out.append(min(lits, 15) << 4 | min(length - 4, 15) if length else min(lits, 15) << 4)
        if lits >= 15:
            size(lits - 15)
        out.extend(src[start:i])
        if length:
            out.extend(back.to_bytes(2, "little"))
            if length >= 19:
                size(length - 19)

    while i < len(src):
        best = back = 0
        at = last.get(src[i:i + 4], -1)
        for _ in range(16):
            if at < 0 or i - at > 65535:
                break
            n = 0
            while i + n < len(src) and src[at + n] == src[i + n]:
                n += 1
            if n > best:
                best, back = n, i - at
            at = older.get(at, -1)
        if best < 4:
            best = 0
        else:
            put(best, back)
        for k in range(i, i + max(best, 1), 1 if best < 64 else 8):
            older[k] = last.get(src[k:k + 4], -1)
            last[src[k:k + 4]] = k
        i += max(best, 1)
        if best:
            start = i
    put(0, 0)
    return bytes(out)


def bake(tag, file, em, size, outline, only):
    W, H = size
    pad = outline + 4
    font = ImageFont.truetype(str(ROOT / "assets/fonts" / file), em)
    # advances always come from the everyday size, so widths measured there hold here
    base = ImageFont.truetype(str(ROOT / "assets/fonts" / file), EM)
    fill = np.zeros((H, W), np.float32)
    glyphs = []
    x = y = row_h = 0
    for ch in CHARS:
        l, t, r, b = font.getbbox(ch, anchor="ls")
        adv = base.getlength(ch) * em / EM
        if only and ch not in only:
            glyphs.append((0, 0, 0, 0, 0, 0, 0))
            continue
        if ch == " " or r <= l:
            glyphs.append((0, 0, 0, 0, 0, 0, adv))
            continue
        gw, gh = r - l + 2 * pad, b - t + 2 * pad
        gw4, gh4 = (gw + 3) & ~3, (gh + 3) & ~3
        if x + gw4 > W:
            x, y, row_h = 0, y + row_h, 0
        if y + gh4 > H:
            raise SystemExit(f"{tag}: atlas overflow")
        img = Image.new("L", (gw4, gh4), 0)
        ImageDraw.Draw(img).text((pad - l, pad - t), ch, font=font, fill=255, anchor="ls")
        fill[y:y + gh4, x:x + gw4] = np.asarray(img, np.float32) / 255.0
        glyphs.append((x, y, gw, gh, l - pad, t - pad, adv))
        x += gw4
        row_h = max(row_h, gh4)
    dil = dilate(fill, outline) if outline else fill
    data = bytearray()
    fi, fa = fill, dil
    for _ in range(LEVELS):
        i8, a8 = np.clip(fi * 255 + 0.5, 0, 255), np.clip(fa * 255 + 0.5, 0, 255)
        data += tile_ia8(i8, a8) if outline else tile_i4(i8)
        fi = fi.reshape(fi.shape[0] // 2, 2, fi.shape[1] // 2, 2).mean(axis=(1, 3))
        fa = fa.reshape(fa.shape[0] // 2, 2, fa.shape[1] // 2, 2).mean(axis=(1, 3))
    lz = pack(bytes(data))
    cap = -font.getbbox("H", anchor="ls")[1]
    ascent, descent = font.getmetrics()
    with open(ROOT / f"src/gen/font_{tag}.c", "w", newline="\n") as f:
        f.write("// SPDX-License-Identifier: OFL-1.1\n")
        f.write("// Copyright 2017 The Barlow Project Authors (https://github.com/jpt/barlow)\n")
        f.write(f"// glyph atlas generated by tools/gen_font.py from {file}; license in assets/fonts/OFL.txt\n")
        f.write('#include "font_data.h"\n\n')
        f.write(f"const FontInfo g_font_{tag}_info = {{{W}, {H}, {LEVELS}, {em}, {cap}, {ascent + descent}, {outline}, {len(data)}}};\n\n")
        f.write(f"const FontGlyph g_font_{tag}_glyphs[{len(CHARS)}] = {{\n")
        for g in glyphs:
            f.write("    {%d, %d, %d, %d, %d, %d, %.2ff},\n" % g)
        f.write("};\n\n")
        f.write(f"const unsigned char g_font_{tag}_lz[{len(lz)}] = {{\n")
        for i in range(0, len(lz), 64):
            f.write(",".join(str(v) for v in lz[i:i + 64]) + ",\n")
        f.write("};\n")
    print(f"{tag}: {file} rows_used={y + row_h}/{H} bytes={len(data)} packed={len(lz)} cap={cap}")
    return len(lz)


def main():
    gen = ROOT / "src/gen"
    gen.mkdir(parents=True, exist_ok=True)
    for old in gen.glob("font_data.c"):
        old.unlink()
    sizes = {f[0]: bake(*f) for f in FONTS}
    with open(gen / "font_data.h", "w", newline="\n") as f:
        f.write("// SPDX-License-Identifier: OFL-1.1\n// Copyright 2017 The Barlow Project Authors (https://github.com/jpt/barlow)\n")
        f.write("// generated by tools/gen_font.py\n#ifndef PI_FONT_DATA_H\n#define PI_FONT_DATA_H\n")
        f.write("typedef struct { short tex_w, tex_h, levels, em, cap_height, line_height, outline; int bytes; } FontInfo;\n")
        f.write("typedef struct { short x, y, w, h, ox, oy; float adv; } FontGlyph;   // ox/oy from pen at baseline\n")
        for tag, n in sizes.items():
            f.write(f"extern const FontInfo g_font_{tag}_info;\nextern const FontGlyph g_font_{tag}_glyphs[{len(CHARS)}];\n")
            f.write(f"extern const unsigned char g_font_{tag}_lz[{n}];\n")
        f.write("#endif\n")


if __name__ == "__main__":
    main()
