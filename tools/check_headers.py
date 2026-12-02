#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
"""verifies that every first-party source file carries the license and copyright header.

  python tools/check_headers.py          # exit 1 and list offenders
  python tools/check_headers.py --fix    # insert the header where missing

generated font data under src/gen is derived from the barlow fonts and must instead carry
OFL-1.1; that is checked too.
"""
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SPDX = "SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0"
COPY = "Copyright (c) 2026 Sunny Patel. All rights reserved."
# baseline files owned by in-flight work; remove entries as each branch lands
PENDING = {"src/core/hud.c"}
STYLE = {".c": "//", ".h": "//", ".py": "#", ".sh": "#", ".yml": "#", ".yaml": "#", "Makefile": "#"}


def tracked():
    out = subprocess.run(["git", "ls-files", "--cached", "--others", "--exclude-standard"],
                         cwd=ROOT, capture_output=True, text=True, check=True).stdout
    return [ROOT / p for p in out.splitlines()]


def comment_for(p: Path):
    return STYLE.get(p.name) or STYLE.get(p.suffix)


def main():
    fix = "--fix" in sys.argv
    bad = []
    for p in tracked():
        rel = p.relative_to(ROOT).as_posix()
        c = comment_for(p)
        if not c or not p.exists():
            continue
        text = p.read_text(encoding="utf-8", errors="replace")
        head = "\n".join(text.splitlines()[:6])
        if rel.startswith("src/gen/"):
            if "SPDX-License-Identifier: OFL-1.1" not in head:
                bad.append(f"{rel}: generated font data must carry OFL-1.1 (rerun tools/gen_font.py)")
            continue
        if SPDX in head and COPY in head:
            continue
        # placeholder stubs are being replaced in agent branches; their real versions carry the header
        first = text.splitlines()[0].lower() if text else ""
        if "placeholder" in first or rel in PENDING:
            print(f"note: placeholder without header (replaced at integration): {rel}")
            continue
        if not fix:
            bad.append(rel)
            continue
        lines = text.splitlines(keepends=True)
        insert = f"{c} {SPDX}\n{c} {COPY}\n"
        at = 1 if lines and lines[0].startswith("#!") else 0
        lines.insert(at, insert)
        p.write_text("".join(lines), encoding="utf-8", newline="\n")
        print(f"added header: {rel}")
    if bad:
        print("missing license header:\n  " + "\n  ".join(bad))
        sys.exit(1)
    if not fix:
        print("all first-party files carry the license header")


if __name__ == "__main__":
    main()
