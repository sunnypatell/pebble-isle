#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
"""headless dolphin test runner.

boots a .dol in a throwaway dolphin user dir with an sd card folder holding
pebble/autotest.txt. the game reads that file, plays itself, writes screenshots
and a log back to the sd card, then powers off. this script collects the
results into build/test/<name>/ (shots/*.png, contact.png, log.txt).

  python tools/dtest.py build/pebble-isle.dol mode=game game=paint
  python tools/dtest.py build/pebble-isle.dol mode=flow --name flow --timeout 400
  python tools/dtest.py build/pebble-isle.dol mode=world --name world3x --hires 3

--hires N replays the scenario a second time with dolphin rendering at N x internal resolution
(4x msaa, 16x anisotropic) and keeps dolphin's own frame dump of every in-game shot in
<out>/hires/. it shows how the game holds up on a pc; shots/ stays the console's 640x480 frame.
"""
import argparse, json, os, re, shutil, subprocess, sys, threading, time
from pathlib import Path

try:
    from PIL import Image, ImageChops, ImageDraw, ImageFont, ImageStat
except ImportError:
    Image = None

DEFAULT_DOLPHIN = os.environ.get("DOLPHIN") or (
    Path(os.environ["LOCALAPPDATA"]) / "Programs/Dolphin-x64/Dolphin.exe" if os.name == "nt" else "dolphin-emu")

# machine-wide cap on concurrent dolphins: many parallel runs oversubscribe the cpu, emulation
# slows below real time and runs time out for reasons unrelated to the code under test
SLOT_DIR = Path(os.environ.get("TEMP", "/tmp")) / "pebble-isle-dtest-slots"
MAX_SLOTS = int(os.environ.get("DTEST_SLOTS", "4"))


def pid_alive(pid: int) -> bool:
    if os.name != "nt":
        try:
            os.kill(pid, 0)
            return True
        except OSError:
            return False
    import ctypes
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    h = k32.OpenProcess(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION
    if not h:
        return False
    code = ctypes.c_ulong()
    ok = k32.GetExitCodeProcess(h, ctypes.byref(code))
    k32.CloseHandle(h)
    return bool(ok) and code.value == 259  # STILL_ACTIVE


class DolphinSlot:
    """blocks until one of MAX_SLOTS machine-wide slots is free; reclaims slots of dead runners."""

    def __enter__(self):
        SLOT_DIR.mkdir(parents=True, exist_ok=True)
        announced = False
        while True:
            for i in range(MAX_SLOTS):
                p = SLOT_DIR / f"slot{i}"
                try:
                    fd = os.open(p, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
                    os.write(fd, str(os.getpid()).encode())
                    os.close(fd)
                    self.path = p
                    return self
                except FileExistsError:
                    try:
                        owner = int(p.read_text().strip() or "0")
                    except (OSError, ValueError):
                        owner = 0
                    if owner and not pid_alive(owner):
                        p.unlink(missing_ok=True)
            if not announced:
                print(f"waiting for a free dolphin slot ({MAX_SLOTS} max)...", flush=True)
                announced = True
            time.sleep(1.0)

    def __exit__(self, *exc):
        self.path.unlink(missing_ok=True)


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
    # the image the build already uses; a bare name would download a second toolchain
    image = re.search(r'IMAGE="([^"]+)"', (Path(__file__).parent / "build.sh").read_text()).group(1)
    cmd = ["docker", "run", "--rm", "-v", f"{elf.parent}:/e", image,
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


HIDDEN_DESKTOP = "pebble-isle-tests"


def run_dolphin(cmd, timeout, visible=False):
    """runs dolphin and waits; returns True on timeout. on windows it runs on a separate,
    never-shown desktop so test windows don't flash on the user's screen or steal focus.
    on timeout it asks dolphin to close first (that syncs the sd card, keeping partial
    logs), then terminates it."""
    if os.name != "nt" or visible:
        proc = subprocess.Popen(cmd)
        try:
            proc.wait(timeout=timeout)
            return False
        except subprocess.TimeoutExpired:
            proc.terminate()
            try:
                proc.wait(timeout=15)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
            return True

    import ctypes
    from ctypes import wintypes as wt
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    u32 = ctypes.WinDLL("user32", use_last_error=True)
    u32.CreateDesktopW.restype = wt.HANDLE
    u32.CreateDesktopW.argtypes = [wt.LPCWSTR, wt.LPCWSTR, wt.LPVOID, wt.DWORD, wt.DWORD, wt.LPVOID]
    u32.CloseDesktop.argtypes = [wt.HANDLE]
    k32.WaitForSingleObject.argtypes = [wt.HANDLE, wt.DWORD]
    k32.WaitForSingleObject.restype = wt.DWORD
    k32.TerminateProcess.argtypes = [wt.HANDLE, wt.UINT]
    k32.CloseHandle.argtypes = [wt.HANDLE]

    class STARTUPINFOW(ctypes.Structure):
        _fields_ = [("cb", wt.DWORD), ("lpReserved", wt.LPWSTR), ("lpDesktop", wt.LPWSTR), ("lpTitle", wt.LPWSTR),
                    ("dwX", wt.DWORD), ("dwY", wt.DWORD), ("dwXSize", wt.DWORD), ("dwYSize", wt.DWORD),
                    ("dwXCountChars", wt.DWORD), ("dwYCountChars", wt.DWORD), ("dwFillAttribute", wt.DWORD),
                    ("dwFlags", wt.DWORD), ("wShowWindow", wt.WORD), ("cbReserved2", wt.WORD),
                    ("lpReserved2", ctypes.c_void_p), ("hStdInput", wt.HANDLE), ("hStdOutput", wt.HANDLE),
                    ("hStdError", wt.HANDLE)]

    class PROCESS_INFORMATION(ctypes.Structure):
        _fields_ = [("hProcess", wt.HANDLE), ("hThread", wt.HANDLE), ("dwProcessId", wt.DWORD), ("dwThreadId", wt.DWORD)]

    GENERIC_ALL, WAIT_TIMEOUT, WM_CLOSE = 0x10000000, 0x102, 0x0010
    hdesk = u32.CreateDesktopW(HIDDEN_DESKTOP, None, None, 0, GENERIC_ALL, None)
    if not hdesk:
        raise OSError(ctypes.get_last_error(), "CreateDesktopW failed")
    si = STARTUPINFOW()
    si.cb = ctypes.sizeof(si)
    si.lpDesktop = HIDDEN_DESKTOP
    pi = PROCESS_INFORMATION()
    cmdline = ctypes.create_unicode_buffer(subprocess.list2cmdline(cmd))
    # below normal priority: a test run never makes the desktop stutter
    if not k32.CreateProcessW(None, cmdline, None, None, False, 0x4000, None, None, ctypes.byref(si), ctypes.byref(pi)):
        err = ctypes.get_last_error()
        u32.CloseDesktop(hdesk)
        raise OSError(err, "CreateProcessW failed")
    timed_out = k32.WaitForSingleObject(pi.hProcess, int(timeout * 1000)) == WAIT_TIMEOUT
    if timed_out:
        EnumProc = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)

        def close_win(hwnd, _):
            pid = wt.DWORD()
            u32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
            if pid.value == pi.dwProcessId:
                u32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
            return True

        u32.EnumDesktopWindows(hdesk, EnumProc(close_win), 0)
        if k32.WaitForSingleObject(pi.hProcess, 15000) == WAIT_TIMEOUT:
            k32.TerminateProcess(pi.hProcess, 1)
            k32.WaitForSingleObject(pi.hProcess, 5000)
    k32.CloseHandle(pi.hThread)
    k32.CloseHandle(pi.hProcess)
    u32.CloseDesktop(hdesk)
    return timed_out


def repeat_runs(a, name):
    """runs the same scenario a.repeat times; passes only if every run passes with one digest."""
    digests, ok = [], True
    for k in range(1, a.repeat + 1):
        args = [sys.executable, __file__, a.dol, *a.script, "--name", f"{name}_r{k}", "--timeout", str(a.timeout),
                "--aspect", a.aspect, "--out-root", a.out_root, "--dolphin", a.dolphin, *[x for c in a.config for x in ("--config", c)],
                *(["--mii-db", a.mii_db] if a.mii_db else []), *(["--mii-card", a.mii_card] if a.mii_card else [])]
        r = subprocess.run(args, capture_output=True, text=True)
        log = (Path(a.out_root) / f"{name}_r{k}" / "log.txt")
        text = log.read_text(errors="replace") if log.exists() else ""
        m = re.search(r"digest=([0-9a-f]{8})", text)
        digests.append(m.group(1) if m else None)
        ok &= r.returncode == 0
        print(f"run {k}: {'PASS' if r.returncode == 0 else 'FAIL'} digest={digests[-1]}")
    same = len(set(digests)) == 1 and digests[0] is not None
    print(f"--- {name}: {'PASS' if ok and same else 'FAIL'} ({'deterministic' if same else 'DIGESTS DIFFER'} over {a.repeat} runs)")
    return 0 if ok and same else 1


MII_LINE = re.compile(r"mii slot=(\d+) id=[0-9a-f]+ name=(.*?) f=([\d,]+)\s*$", re.M)
MII_DONE = re.compile(r"miitest: status=(\w+) count=(\d+)")


def check_miis(log_text: str, db: Path):
    """compares what mode=miitest logged with the database's .expect.json (tools/mii/mkdb.py)."""
    exp_path = db.with_suffix(".expect.json")
    if not exp_path.exists():
        return []
    exp = json.loads(exp_path.read_text(encoding="utf-8"))
    done = MII_DONE.search(log_text)
    if not done:
        return ["miitest never reported its status"]
    errs = []
    if (done.group(1), int(done.group(2))) != (exp["status"], exp["count"]):
        errs.append(f"status {done.group(1)} count {done.group(2)}, want {exp['status']} {exp['count']}")
    got = {m.group(1): (m.group(2), [int(v) for v in m.group(3).split(",")]) for m in MII_LINE.finditer(log_text)}
    for slot in sorted(set(got) | set(exp["slots"]), key=int):
        if slot not in got or slot not in exp["slots"]:
            errs.append(f"slot {slot}: {'not imported' if slot not in got else 'imported but should not be'}")
            continue
        name, f = got[slot]
        want = exp["slots"][slot]
        if name != want["name"]:
            errs.append(f"slot {slot}: name {name!r}, want {want['name']!r}")
        if f != want["f"]:
            diff = [i for i, (x, y) in enumerate(zip(f, want["f"])) if x != y]
            errs.append(f"slot {slot}: fields differ at {diff[:6]} (len {len(f)} vs {len(want['f'])})")
    return errs


def write_profile(user: Path, sd: Path, a, hires=0, last=0):
    """throwaway dolphin user dir + sd card folder holding the autotest script; last > 0 ends the run there."""
    (user / "Config").mkdir(parents=True)
    (sd / "pebble").mkdir(parents=True)
    script = [s for s in a.script if not (last and s.startswith("max_frames="))] + ([f"max_frames={last}"] if last else [])
    (sd / "pebble" / "autotest.txt").write_text("\n".join(script) + "\n")
    if a.mii_card:
        shutil.copyfile(a.mii_card, sd / "pebble" / "RFL_DB.dat")
    if a.mii_db:
        # dolphin's nand root is <user>/Wii; only ever the throwaway profile, never the user's own
        facelib = user / "Wii" / "shared2" / "menu" / "FaceLib"
        facelib.mkdir(parents=True)
        shutil.copyfile(a.mii_db, facelib / "RFL_DB.dat")

    main_ini = {
        "Core": {"GFXBackend": "Vulkan", "EmulationSpeed": a.speed, "WiiSDCard": "True",
                 "WiiSDCardEnableFolderSync": "True", "WiiSDCardAllowWrites": "True", "SkipIPL": "True",
                 # explicit size: unset, dolphin pads every run's sd image to 512 mb, which thrashed the disk
                 "WiiSDCardFilesize": str(256 * 1024 * 1024)},
        "General": {"WiiSDCardSyncFolder": str(sd)},
        # no modal panic dialogs: they block headless runs. faults go to the log and fail the test
        "Interface": {"ConfirmStop": "False", "PauseOnFocusLost": "False", "UsePanicHandlers": "False"},
        "Analytics": {"PermissionAsked": "True", "Enabled": "False"},
        "AutoUpdate": {"UpdateTrack": ""},
        "DSP": {"Backend": "No Audio Output", "DumpAudio": str((a.audio_dump or a.video > 0) and not hires), "DumpAudioSilent": "True"},
    }
    gfx_ini = {
        "Settings": {"InternalResolution": "1", "ShaderCompilationMode": "0"},
        "Hacks": {"EFBToTextureEnable": "False"},
    }
    if hires:
        # every presented frame goes to Dump/Frames as a png at the raw internal resolution.
        # png level 1: dolphin encodes on one thread, so higher levels only slow the run down
        main_ini["Movie"] = {"DumpFrames": "True", "DumpFramesSilent": "True"}
        gfx_ini["Settings"].update({"InternalResolution": str(hires), "MSAA": "4", "SSAA": "False",
                                    "DumpFramesAsImages": "True", "FrameDumpsResolutionType": "2",
                                    "PNGCompressionLevel": "1"})
        gfx_ini["Enhancements"] = {"MaxAnisotropy": "4"}  # log2: 16x
    elif a.video > 0:
        # footage: the whole run as one compressed video at n x, aspect corrected, beside the audio dump
        main_ini["Movie"] = {"DumpFrames": "True", "DumpFramesSilent": "True"}
        gfx_ini["Settings"].update({"InternalResolution": str(a.video), "MSAA": "4", "SSAA": "False",
                                    "DumpFramesAsImages": "False", "FrameDumpsResolutionType": "1",
                                    "BitrateKbps": "60000"})
        gfx_ini["Enhancements"] = {"MaxAnisotropy": "4"}
    write_ini(user / "Config" / "Dolphin.ini", main_ini)
    write_ini(user / "Config" / "GFX.ini", gfx_ini)
    write_ini(user / "Config" / "Logger.ini", {
        "Options": {"WriteToFile": "True", "WriteToConsole": "False", "WriteToWindow": "False", "Verbosity": "3"},
        "Logs": {k: "True" for k in ("MASTER", "MEMMAP", "POWERPC", "OSREPORT", "OSREPORT_HLE", "VIDEO", "EXPANSIONINTERFACE")},
    })


class HiresCollector(threading.Thread):
    """prunes dolphin's frame dumps while it runs. dumping every frame of a match at 3x is tens of
    gigabytes, so each dump is compared with the in-game shots as it lands and deleted unless it is
    the closest match so far for one of them (or an every-nth filmstrip frame)."""

    THUMB = (96, 72)

    def __init__(self, frames: Path, shots, every=0):
        super().__init__(daemon=True)
        self.frames, self.every = frames, every
        self.refs = [(p.stem, self.thumb(Image.open(p))) for p in shots]
        self.best = {}      # shot name -> (distance, dump index)
        self.strip = []     # dump indices kept for the filmstrip
        self.seen = 0       # highest dump index handled
        self.count = 0
        self.size = None
        self.finished = threading.Event()

    @classmethod
    def thumb(cls, im):
        im = im.convert("RGB")
        k = max(1, im.width // (cls.THUMB[0] * 2))
        return (im.reduce(k) if k > 1 else im).resize(cls.THUMB, Image.BILINEAR)

    def path(self, i):
        return self.frames / f"framedump_{i}.png"

    def held(self):
        return {i for _, i in self.best.values()} | set(self.strip)

    def take(self, i):
        with Image.open(self.path(i)) as im:
            self.size = im.size
            t = self.thumb(im)
        self.count += 1
        before = self.held()
        for name, ref in self.refs:
            d = sum(ImageStat.Stat(ImageChops.difference(t, ref)).mean) / 3
            if name not in self.best or d < self.best[name][0]:
                self.best[name] = (d, i)
        if self.every and self.count % self.every == 0:
            self.strip.append(i)
        for dead in (before | {i}) - self.held():
            self.path(dead).unlink(missing_ok=True)

    def sweep(self, final):
        idx = sorted(int(p.stem.split("_")[1]) for p in self.frames.glob("framedump_*.png"))
        # the newest dump may still be open in dolphin: leave it until a newer one exists
        for i in idx if final else idx[:-1]:
            if i > self.seen:
                try:
                    self.take(i)
                except OSError:
                    if not final:
                        return
                self.seen = i

    def run(self):
        while not self.finished.is_set():
            self.sweep(False)
            self.finished.wait(0.1)
        self.sweep(True)

    def collect(self, dest: Path, widescreen):
        """moves the kept dumps to dest, named after their shot; returns [(name, distance)]."""
        dest.mkdir(exist_ok=True)

        def save(i, name):
            src = self.path(i)
            if not src.exists():
                return False
            if widescreen:
                # the dump is the anamorphic framebuffer; stretch it the way shots/ are stretched
                with Image.open(src) as im:
                    im = im.convert("RGB").resize((round(im.height * 16 / 9), im.height), Image.LANCZOS)
                    im.save(dest / name, compress_level=3)
            else:
                shutil.copy(src, dest / name)
            return True

        out = [(name, d) for name, (d, i) in sorted(self.best.items()) if save(i, f"{name}.png")]
        for i in self.strip:
            save(i, f"f{i:06d}.png")
        return out


def hires_pass(a, out: Path, dol, shots, overrides, widescreen, log_text):
    """second run of the same scenario at a.hires x internal resolution; fills <out>/hires/."""
    user, sd = out / "hires-user", out / "hires-sd"
    # every frame costs a png here, so the replay ends just after its last shot
    taken = [int(n) for n in re.findall(r"^\[ *(\d+)\] shot ", log_text, re.M)]
    write_profile(user, sd, a, hires=a.hires, last=max(taken) + 30 if taken and not a.hires_every else 0)
    frames = user / "Dump" / "Frames"
    frames.mkdir(parents=True)
    col = HiresCollector(frames, shots, a.hires_every)
    col.start()
    t0 = time.time()
    cmd = [a.dolphin, "-u", str(user), "-b", *[x for o in overrides for x in ("-C", o)], "-e", dol]
    # encoding a png per frame makes this run many times slower than the unthrottled one
    timed_out = run_dolphin(cmd, a.timeout * 10, a.visible)
    col.finished.set()
    col.join()
    kept = col.collect(out / "hires", widescreen)
    if not a.keep_profile:
        for heavy in (user, sd):
            shutil.rmtree(heavy, ignore_errors=True)
    w, h = col.size or (0, 0)
    print(f"hires: {len(kept)}/{len(shots)} shots + {len(col.strip)} filmstrip frames at {a.hires}x ({w}x{h}) from "
          f"{col.count} dumped frames in {time.time() - t0:.1f}s{' (TIMEOUT)' if timed_out else ''} -> {out / 'hires'}")
    # a shot with no close dump means dolphin skipped that frame; the nearest neighbour is kept instead
    for name, d in kept:
        if d > 6.0:
            print(f"hires: {name} has no exact frame (difference {d:.1f}); nearest kept")


def media_seconds(p):
    """how long a dump plays, from its last packet: a dump's header can miss its length."""
    cmd = ["ffprobe", "-v", "error", "-show_entries", "packet=pts_time,duration_time", "-of", "csv=p=0", str(p)]
    last = subprocess.run(cmd, capture_output=True, text=True, check=True).stdout.split()[-1]
    return sum(float(x) for x in last.split(",") if x)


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
    ap.add_argument("--video", type=int, default=0, metavar="N",
                    help="record the run as <out>/video.mp4 at N x internal resolution with its audio (footage)")
    ap.add_argument("--dolphin", default=str(DEFAULT_DOLPHIN), help="its program file; DOLPHIN in the environment works too")
    ap.add_argument("--out-root", default="build/test")
    ap.add_argument("--visible", action="store_true", help="show the dolphin window instead of the hidden desktop")
    ap.add_argument("--keep-profile", action="store_true", help="keep the throwaway dolphin profile and raw sd folder")
    ap.add_argument("--repeat", type=int, default=1, help="run n times and require identical determinism digests")
    ap.add_argument("--aspect", choices=["16:9", "4:3"], default="16:9", help="console tv aspect setting")
    ap.add_argument("--config", action="append", default=[], metavar="SYSTEM.SECTION.KEY=VALUE",
                    help="extra dolphin config override, e.g. SYSCONF.IPL.E60=False for pal 50 hz")
    ap.add_argument("--mii-db", metavar="FILE", help="copied to the throwaway nand as /shared2/menu/FaceLib/RFL_DB.dat "
                    "before boot; a FILE.expect.json beside it (tools/mii/mkdb.py) is checked against the log")
    ap.add_argument("--mii-card", metavar="FILE", help="copied to the sd card as pebble/RFL_DB.dat, the way a player "
                    "brings an exported database; checked against FILE.expect.json like --mii-db")
    ap.add_argument("--hires", type=int, default=0, metavar="N",
                    help="replay at N x internal resolution with msaa and anisotropic filtering and keep "
                         "dolphin's frame dump of every shot in <out>/hires/ (slow: every frame is encoded)")
    ap.add_argument("--hires-every", type=int, default=0, metavar="K",
                    help="with --hires: also keep every Kth dumped frame as hires/f<index>.png (filmstrips)")
    a = ap.parse_args()
    if not shutil.which(a.dolphin):
        ap.error(f"no dolphin at {a.dolphin}: set DOLPHIN or pass --dolphin with its program file")
    if a.hires and (a.repeat > 1 or Image is None):
        ap.error("--hires needs pillow and cannot be combined with --repeat")

    kv = dict(s.split("=", 1) for s in a.script if "=" in s)
    name = a.name or kv.get("game") or kv.get("mode") or "run"
    if a.repeat > 1:
        sys.exit(repeat_runs(a, name))
    out = Path(a.out_root, name).resolve()
    if out.exists():
        shutil.rmtree(out, ignore_errors=True)
    user, sd = out / "dolphin-user", out / "sd"
    write_profile(user, sd, a)

    dol = str(Path(a.dol).resolve())
    with DolphinSlot():
        t0 = time.time()
        overrides = [*a.config, f"SYSCONF.IPL.AR={'True' if a.aspect == '16:9' else 'False'}"]
        cmd = [a.dolphin, "-u", str(user), "-b", *[x for o in overrides for x in ("-C", o)], "-e", dol]
        timed_out = run_dolphin(cmd, a.timeout, a.visible)
        res = sd / "pebble" / "test"
        log = res / "log.txt"
        # now and then dolphin stalls before the game starts and leaves no log at all: launch once more
        if timed_out and (not log.exists() or log.stat().st_size == 0):
            print(f"--- {name}: no log after {a.timeout:.0f}s, emulator never started the game; retrying once", flush=True)
            timed_out = run_dolphin(cmd, a.timeout, a.visible)
        elapsed = time.time() - t0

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

    if a.hires and pngs:
        with DolphinSlot():
            hires_pass(a, out, dol, pngs, overrides, widescreen, log_text)

    if a.audio_dump or a.video > 0:
        # dolphin starts a new dump file when the dsp sample rate changes; the largest holds the session
        dumps = sorted((user / "Dump" / "Audio").glob("*dspdump*.wav"), key=lambda p: p.stat().st_size)
        if dumps:
            shutil.copy(dumps[-1], out / "audio.wav")
    if a.video > 0:
        clips = sorted((user / "Dump" / "Frames").glob("*.avi"), key=lambda p: p.stat().st_size)
        if clips:
            # one edit-ready file: picture and the game's own sound, lightly compressed
            cmd = ["ffmpeg", "-y", "-loglevel", "error", "-i", str(clips[-1])]
            if (out / "audio.wav").exists():
                # the sound dump can start seconds before the picture, so the two are lined up at their ends;
                # dolphin stops with the last 40 ms or so of pictures unwritten (timed on countdown ticks)
                lead = media_seconds(out / "audio.wav") - media_seconds(clips[-1]) - 0.04
                cmd += ["-ss" if lead > 0 else "-itsoffset", f"{abs(lead):.4f}", "-i", str(out / "audio.wav"), "-c:a", "aac", "-b:a", "256k", "-shortest"]
            cmd += ["-c:v", "libx264", "-preset", "slow", "-crf", "14", "-pix_fmt", "yuv420p", str(out / "video.mp4")]
            subprocess.run(cmd, check=False)
            print(f"video: {out / 'video.mp4'}")
        else:
            print("video: dolphin wrote no frame dump")

    dlog = user / "Logs" / "dolphin.log"
    faults = scan_faults(dlog, Path(a.dol).resolve().with_suffix(".elf"))
    if dlog.exists():
        shutil.copy(dlog, out / "dolphin.log")
    # dolphin occasionally ignores the power-off under heavy host load. if the game itself logged
    # its result, the run is valid; only the emulator was slow to exit
    slow_exit = timed_out and "RESULT " in log_text
    mii_src = a.mii_card or a.mii_db
    mii_errs = check_miis(log_text, Path(mii_src)) if mii_src else []
    passed = "RESULT PASS" in log_text and (not timed_out or slow_exit) and not faults and not mii_errs
    if not a.keep_profile:
        # results are extracted; the profile (with its sd image) and raw tga shots are disposable
        for heavy in (user, sd):
            if heavy.parent == out and heavy.name in ("dolphin-user", "sd"):
                shutil.rmtree(heavy, ignore_errors=True)
    print(log_text[-4000:] if log_text else "(no log written: game never reached test_finish or sd sync failed)")
    for f in faults:
        print("CPU FAULT:", f)
    for e in mii_errs:
        print("MII MISMATCH:", e)
    note = " (dolphin slow to exit after the game finished)" if slow_exit else " (TIMEOUT)" if timed_out else ""
    print(f"--- {name}: {'PASS' if passed else 'FAIL'}{note} in {elapsed:.1f}s, "
          f"{len(pngs)} shots -> {out}")
    if pngs:
        print(f"contact sheet: {out / 'contact.png'}")
    sys.exit(0 if passed else 1)


if __name__ == "__main__":
    main()
