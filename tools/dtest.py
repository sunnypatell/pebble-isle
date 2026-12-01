#!/usr/bin/env python3
"""headless dolphin test runner.

boots a .dol in a throwaway dolphin user dir with an sd card folder holding
pebble/autotest.txt. the game reads that file, plays itself, writes screenshots
and a log back to the sd card, then powers off. this script collects the
results into build/test/<name>/ (shots/*.png, contact.png, log.txt).

  python tools/dtest.py build/pebble-isle.dol mode=game game=paint
  python tools/dtest.py build/pebble-isle.dol mode=flow --name flow --timeout 400
"""
import argparse, os, re, shutil, subprocess, sys, time
from pathlib import Path

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:
    Image = None

DEFAULT_DOLPHIN = Path(os.environ.get("LOCALAPPDATA", "")) / "Programs/Dolphin-x64/Dolphin.exe"


def write_ini(path: Path, sections: dict):
    lines = []
    for sec, kv in sections.items():
        lines.append(f"[{sec}]")
        lines += [f"{k} = {v}" for k, v in kv.items()]
    path.write_text("\n".join(lines) + "\n")


FAULT_RE = re.compile(r"(Invalid (?:read|write)[^\r\n]*|Unknown instruction[^\r\n]*|[A-Z]+ exception[^\r\n]*)")
PC_RE = re.compile(r"PC = (0x[0-9a-fA-F]{8})")


def addr2line(elf: Path, pcs):
    if not elf.exists() or not pcs:
        return {}
    cmd = ["docker", "run", "--rm", "-v", f"{elf.parent}:/e", "devkitpro/devkitppc",
           "/opt/devkitpro/devkitPPC/bin/powerpc-eabi-addr2line", "-f", "-p", "-e", f"/e/{elf.name}", *pcs]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=60,
                           env={**os.environ, "MSYS_NO_PATHCONV": "1"})
        return dict(zip(pcs, r.stdout.strip().splitlines()))
    except Exception:
        return {}


def scan_faults(log: Path, elf: Path):
    """cpu faults dolphin logged (invalid reads/writes etc), pcs mapped to source lines."""
    if not log.exists():
        return []
    hits = FAULT_RE.findall(log.read_text(errors="replace"))
    uniq = list(dict.fromkeys(hits))[:12]
    pcs = list(dict.fromkeys(m for h in uniq for m in PC_RE.findall(h)))
    where = addr2line(elf, pcs)
    out = []
    for h in uniq:
        pc = PC_RE.search(h)
        out.append(h + (f"  ->  {where.get(pc.group(1), '?')}" if pc else ""))
    if len(hits) > len(uniq):
        out.append(f"... {len(hits)} fault lines total")
    return out


def contact_sheet(pngs, dest: Path, cols=3, tw=427, th=240):
    if not pngs:
        return
    rows = (len(pngs) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * tw, rows * (th + 18)), (20, 20, 28))
    draw = ImageDraw.Draw(sheet)
    for i, p in enumerate(pngs):
        im = Image.open(p).convert("RGB").resize((tw, th), Image.LANCZOS)
        x, y = (i % cols) * tw, (i // cols) * (th + 18)
        sheet.paste(im, (x, y + 18))
        draw.text((x + 4, y + 3), p.stem, fill=(230, 230, 240))
    sheet.save(dest)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dol")
    ap.add_argument("script", nargs="*", help="key=value lines written to autotest.txt")
    ap.add_argument("--name", help="output folder name (default: game or mode value)")
    ap.add_argument("--timeout", type=float, default=300)
    ap.add_argument("--speed", default="0", help="emulation speed, 0 = unlimited, 1 = realtime")
    ap.add_argument("--audio-dump", action="store_true", help="dump dsp audio to <out>/audio.wav")
    ap.add_argument("--dolphin", default=str(DEFAULT_DOLPHIN))
    ap.add_argument("--out-root", default="build/test")
    a = ap.parse_args()

    kv = dict(s.split("=", 1) for s in a.script if "=" in s)
    name = a.name or kv.get("game") or kv.get("mode") or "run"
    out = Path(a.out_root, name).resolve()
    if out.exists():
        shutil.rmtree(out, ignore_errors=True)
    user, sd = out / "dolphin-user", out / "sd"
    (user / "Config").mkdir(parents=True)
    (sd / "pebble").mkdir(parents=True)
    (sd / "pebble" / "autotest.txt").write_text("\n".join(a.script) + "\n")

    write_ini(user / "Config" / "Dolphin.ini", {
        "Core": {"GFXBackend": "Vulkan", "EmulationSpeed": a.speed, "WiiSDCard": "True",
                 "WiiSDCardEnableFolderSync": "True", "WiiSDCardAllowWrites": "True", "SkipIPL": "True"},
        "General": {"WiiSDCardSyncFolder": str(sd)},
        # no modal panic dialogs: they block headless runs. faults go to the log and fail the test
        "Interface": {"ConfirmStop": "False", "PauseOnFocusLost": "False", "UsePanicHandlers": "False"},
        "Analytics": {"PermissionAsked": "True", "Enabled": "False"},
        "AutoUpdate": {"UpdateTrack": ""},
        "DSP": {"Backend": "No Audio Output", "DumpAudio": str(a.audio_dump), "DumpAudioSilent": "True"},
    })
    write_ini(user / "Config" / "GFX.ini", {
        "Settings": {"InternalResolution": "1", "ShaderCompilationMode": "0"},
        "Hacks": {"EFBToTextureEnable": "False"},
    })

    write_ini(user / "Config" / "Logger.ini", {
        "Options": {"WriteToFile": "True", "WriteToConsole": "False", "WriteToWindow": "False", "Verbosity": "3"},
        "Logs": {k: "True" for k in ("MASTER", "MEMMAP", "POWERPC", "OSREPORT", "OSREPORT_HLE", "VIDEO", "EXPANSIONINTERFACE")},
    })

    dol = str(Path(a.dol).resolve())
    t0 = time.time()
    proc = subprocess.Popen([a.dolphin, "-u", str(user), "-b", "-e", dol])
    timed_out = False
    try:
        proc.wait(timeout=a.timeout)
    except subprocess.TimeoutExpired:
        timed_out = True
        proc.kill()
        proc.wait()
    elapsed = time.time() - t0

    res = sd / "pebble" / "test"
    log = res / "log.txt"
    log_text = log.read_text(errors="replace") if log.exists() else ""
    (out / "log.txt").write_text(log_text)

    widescreen = "aspect=16:9" in log_text
    shots_dir = out / "shots"
    shots_dir.mkdir(exist_ok=True)
    pngs = []
    if Image and res.exists():
        for tga in sorted(res.glob("*.tga")):
            im = Image.open(tga).convert("RGB")
            if widescreen:
                im = im.resize((round(im.height * 16 / 9), im.height), Image.LANCZOS)
            p = shots_dir / (tga.stem + ".png")
            im.save(p)
            pngs.append(p)
        contact_sheet(pngs, out / "contact.png")

    if a.audio_dump:
        dumps = sorted((user / "Dump" / "Audio").glob("*dspdump.wav"))
        if dumps:
            shutil.copy(dumps[-1], out / "audio.wav")

    dlog = user / "Logs" / "dolphin.log"
    faults = scan_faults(dlog, Path(a.dol).resolve().with_suffix(".elf"))
    if dlog.exists():
        shutil.copy(dlog, out / "dolphin.log")
    passed = "RESULT PASS" in log_text and not timed_out and not faults
    print(log_text[-4000:] if log_text else "(no log written: game never reached test_finish or sd sync failed)")
    for f in faults:
        print("CPU FAULT:", f)
    print(f"--- {name}: {'PASS' if passed else 'FAIL'}{' (TIMEOUT)' if timed_out else ''} in {elapsed:.1f}s, "
          f"{len(pngs)} shots -> {out}")
    if pngs:
        print(f"contact sheet: {out / 'contact.png'}")
    sys.exit(0 if passed else 1)


if __name__ == "__main__":
    main()
