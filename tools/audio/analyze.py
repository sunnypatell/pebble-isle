#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
"""measures the native renders in build/audio and (optionally) the dolphin dump.

  python tools/audio/analyze.py               # music + sfx + spectrograms
  python tools/audio/analyze.py --wii         # also compare build/test/audio dump vs replica.wav
  python tools/audio/analyze.py --stems       # per-part loudness inside each song (render.exe stems first)

loudness is itu bs.1770 (k-weighted, gated); true peak is 4x oversampled.
writes build/audio/analysis/report.json and *.png spectrograms.
"""
import argparse, json, wave
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw
from scipy import signal

ROOT = Path(__file__).resolve().parents[2]
AUD = ROOT / "build" / "audio"
OUT = AUD / "analysis"


def load(p):
    with wave.open(str(p)) as w:
        sr, ch, n = w.getframerate(), w.getnchannels(), w.getnframes()
        d = np.frombuffer(w.readframes(n), dtype="<i2").astype(np.float32) / 32768.0
    return d.reshape(-1, ch), sr


def kweight(x, sr):
    # bs.1770 pre-filter, designed for the actual rate
    f0, g, q = 1681.974450955533, 3.999843853973347, 0.7071752369554196
    k = np.tan(np.pi * f0 / sr)
    vh, vb = 10 ** (g / 20), 10 ** (g / 20) ** 0.4996667741545416
    a0 = 1 + k / q + k * k
    b1 = [(vh + vb * k / q + k * k) / a0, 2 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0]
    a1 = [1, 2 * (k * k - 1) / a0, (1 - k / q + k * k) / a0]
    f0, q = 38.13547087602444, 0.5003270373238773
    k = np.tan(np.pi * f0 / sr)
    a2 = [1, 2 * (k * k - 1) / (1 + k / q + k * k), (1 - k / q + k * k) / (1 + k / q + k * k)]
    b2 = [1, -2, 1]
    y = signal.lfilter(b1, a1, x, axis=0)
    return signal.lfilter(b2, a2, y, axis=0)


def block_loudness(x, sr, win, hop):
    y = kweight(x, sr)
    p = (y ** 2).sum(axis=1)
    c = np.concatenate([[0], np.cumsum(p)])
    n, h = int(win * sr), int(hop * sr)
    if len(p) < n:
        return np.array([-70.0])
    starts = np.arange(0, len(p) - n + 1, h)
    ms = (c[starts + n] - c[starts]) / n
    return -0.691 + 10 * np.log10(np.maximum(ms, 1e-12))


def lufs(x, sr):
    l = block_loudness(x, sr, 0.4, 0.1)
    l = l[l > -70]
    if not len(l):
        return -70.0
    rel = 10 * np.log10(np.mean(10 ** (l / 10))) - 10
    l = l[l > rel]
    return float(10 * np.log10(np.mean(10 ** (l / 10))))


def true_peak(x):
    up = signal.resample_poly(x, 4, 1, axis=0)
    return float(np.abs(up).max())


def db(v):
    return 20 * np.log10(max(v, 1e-9))


def click_scan(x, sr):
    """sample-level discontinuities: a 2nd difference far above the local high-band level."""
    m = x.mean(axis=1)
    d2 = np.abs(np.diff(m, 2))
    n = int(0.005 * sr)
    loc = np.sqrt(np.convolve(d2 ** 2, np.ones(n) / n, mode="same")) + 1e-5
    ratio = d2 / loc
    hits = np.where((ratio > 9) & (d2 > 0.02))[0]
    return len(hits), (hits[:8] / sr).round(3).tolist()


def seam_report(x, sr, intro, loop):
    """compares the loop1->loop2 seam with the loop2->loop3 seam (render must extend past 2 loops)."""
    w = int(0.75 * sr)
    s1, s2 = intro + loop, intro + 2 * loop
    if s2 + w > len(x):
        return None
    a, b = x[s1 - w:s1 + w].mean(axis=1), x[s2 - w:s2 + w].mean(axis=1)
    corr = float(np.corrcoef(a, b)[0, 1])
    # 1/3-octave band energies over 100 ms frames: what the ear integrates, insensitive to the
    # random start phases of unison heads (which make raw waveforms differ loop to loop)
    def bands(sig):
        f, _, z = signal.stft(sig, sr, nperseg=4800, noverlap=0)
        p = np.abs(z) ** 2
        edges = 50 * 2 ** (np.arange(0, 28) / 3)
        out = [p[(f >= lo) & (f < hi)].sum(axis=0) for lo, hi in zip(edges[:-1], edges[1:])]
        return 10 * np.log10(np.array(out) + 1e-10)
    ba, bb = bands(a), bands(b)
    keep = ba > ba.max() - 40
    err = float(np.mean(np.abs(ba[keep] - bb[keep])))
    # local discontinuity right at the seam vs its neighbourhood
    seg = x[s1 - 2048:s1 + 2048].mean(axis=1)
    d2 = np.abs(np.diff(seg, 2))
    jump = float(d2[2040:2050].max() / (np.percentile(d2, 99) + 1e-9))
    # loop 1 head vs loop 2 head: same music, only the carried-over tails differ
    h1, h2 = x[intro:intro + 4 * sr].mean(axis=1), x[s1:s1 + 4 * sr].mean(axis=1)
    head = float(np.corrcoef(h1, h2)[0, 1])
    return {"seam_corr": round(corr, 4), "seam_spec_diff_db": round(float(err), 2), "seam_jump_ratio": round(jump, 2),
            "head_corr": round(head, 4)}


# ------------------------------------------------------------------ spectrograms

def colormap(v):
    stops = np.array([[0, 0, 4], [40, 11, 84], [101, 21, 110], [159, 42, 99], [212, 72, 66], [245, 125, 21],
                      [250, 193, 39], [252, 255, 164]], dtype=np.float32)
    t = np.clip(v, 0, 1) * (len(stops) - 1)
    i = np.minimum(t.astype(int), len(stops) - 2)
    f = (t - i)[..., None]
    return (stops[i] * (1 - f) + stops[i + 1] * f).astype(np.uint8)


def spectro_png(x, sr, path, marks=(), title="", width=1600, height=300, fmin=40, fmax=16000):
    m = x.mean(axis=1) if x.ndim > 1 else x
    nfft, hop = 2048, max(256, len(m) // width)
    f, t, z = signal.stft(m, sr, nperseg=nfft, noverlap=nfft - hop if hop < nfft else 0, boundary=None)
    mag = 20 * np.log10(np.abs(z) + 1e-7)
    logf = np.geomspace(fmin, fmax, height)
    rows = np.interp(logf, f, np.arange(len(f))).astype(int)
    img = mag[rows][::-1]
    img = (img + 100) / 100
    cols = min(img.shape[1], width)
    idx = np.linspace(0, img.shape[1] - 1, cols).astype(int)
    rgb = colormap(img[:, idx])
    im = Image.fromarray(rgb, "RGB")
    dr = ImageDraw.Draw(im)
    dur = len(m) / sr
    for s, label in marks:
        px = int(s / dur * cols)
        dr.line([(px, 0), (px, height)], fill=(120, 255, 120), width=1)
        dr.text((px + 3, 3), label, fill=(200, 255, 200))
    for hz in (100, 1000, 10000):
        py = height - 1 - int(np.log(hz / fmin) / np.log(fmax / fmin) * height)
        dr.line([(0, py), (10, py)], fill=(255, 255, 255))
        dr.text((12, py - 6), f"{hz}", fill=(255, 255, 255))
    dr.text((cols - 8 * len(title) - 4, 3), title, fill=(255, 255, 255))
    im.save(path)


# ------------------------------------------------------------------ reports

def music_report(items, rep):
    print("\nmusic (intro + 2 loops)          LUFS   ST-max  TP dBFS  rms dBFS  DC        L-R dB  corr   clicks  seam(corr/specdiff/jump) head")
    for it in items:
        tail, sr = load(AUD / it["file"])
        x = tail[: it["intro"] + 2 * it["loop"]]
        L = lufs(x, sr)
        st = block_loudness(x, sr, 3.0, 1.0)
        tp = true_peak(x)
        rms = np.sqrt((x ** 2).mean())
        dc = x.mean(axis=0)
        bal = db(np.sqrt((x[:, 0] ** 2).mean())) - db(np.sqrt((x[:, 1] ** 2).mean()))
        corr = float(np.corrcoef(x[:, 0], x[:, 1])[0, 1])
        nclick, where = click_scan(x, sr)
        seam = seam_report(tail, sr, it["intro"], it["loop"])
        r = dict(name=it["name"], lufs=round(L, 2), st_max=round(float(st.max()), 2), st_p10=round(float(np.percentile(st, 10)), 2),
                 true_peak_dbfs=round(db(tp), 2), rms_dbfs=round(db(rms), 2), dc=[round(float(v), 5) for v in dc],
                 lr_balance_db=round(float(bal), 2), lr_corr=round(corr, 3), clicks=nclick, click_at=where, **(seam or {}))
        rep["music"].append(r)
        print(f"  {it['name']:<30} {L:6.1f}  {st.max():6.1f}  {db(tp):7.2f}  {db(rms):7.1f}  "
              f"{dc[0]:+.4f}/{dc[1]:+.4f} {bal:+5.2f}  {corr:5.2f}  {nclick:5d}   "
              f"{seam['seam_corr']:.3f}/{seam['seam_spec_diff_db']:.2f}dB/{seam['seam_jump_ratio']:.1f}  {seam['head_corr']:.3f}")
        bar = 4 * 60 / it["bpm"]
        marks = [(it["intro"] / sr, "loop"), ((it["intro"] + it["loop"]) / sr, "loop2")]
        spectro_png(x, sr, OUT / f"music_{it['name']}.png", marks, it["name"])


def sfx_report(items, rep, music_lufs):
    print("\nsfx (vol 1, centre)          M-max LUFS  vs music  TP dBFS   len->-60dB  start/end   DC      clicks")
    rows = []
    for it in items:
        x, sr = load(AUD / it["file"])
        mom = block_loudness(x, sr, 0.4, 0.05)
        mmax = float(mom.max())
        tp = true_peak(x)
        env = np.abs(x).max(axis=1)
        above = np.where(env > 0.001)[0]
        dur = (above[-1] / sr) if len(above) else 0
        dc = float(x.mean())
        nclick, _ = click_scan(x, sr)
        raws = sorted((AUD / "raw").glob(f"sfx_{it['name']}_v*_*hz.wav"))
        edge = 0.0
        for rp in raws:
            r, _ = load(rp)
            edge = max(edge, abs(float(r[0, 0])), abs(float(r[-1, 0])))
        seam = None
        if it.get("loop_frames"):
            rr, _ = load(raws[0])
            a = rr[:, 0]
            jump = abs(a[0] - a[-1])
            typ = np.percentile(np.abs(np.diff(a)), 99)
            seam = round(float(jump / (typ + 1e-9)), 2)
        r = dict(name=it["name"], momentary_max=round(mmax, 2), vs_music_lu=round(mmax - music_lufs, 1),
                 true_peak_dbfs=round(db(tp), 2), dur_60db=round(float(dur), 3), raw_edge=round(edge, 4),
                 dc=round(dc, 5), clicks=nclick, loop_seam_ratio=seam, vars=it["vars"])
        rep["sfx"].append(r)
        rows.append((x, it["name"]))
        print(f"  {it['name']:<26} {mmax:7.1f}   {mmax - music_lufs:+6.1f}  {db(tp):7.2f}   {dur:8.3f}s   {edge:.4f}    "
              f"{dc:+.5f} {nclick:4d}" + (f"  loop seam {seam}" if seam is not None else ""))
    # one contact sheet of all sfx spectrograms
    tiles = []
    for x, name in rows:
        p = OUT / f"_sfx_{name}.png"
        spectro_png(x, 48000, p, (), name, width=400, height=120)
        with Image.open(p) as im:
            tiles.append(im.copy())
        p.unlink()
    cols = 4
    sheet = Image.new("RGB", (cols * 400, ((len(tiles) + cols - 1) // cols) * 124), (10, 10, 16))
    for i, t in enumerate(tiles):
        sheet.paste(t, ((i % cols) * 400, (i // cols) * 124))
    sheet.save(OUT / "sfx_sheet.png")


def band_power(x, sr, lo=1000, hi=4000):
    f, p = signal.welch(x.mean(axis=1), sr, nperseg=4096)
    return float(p[(f >= lo) & (f < hi)].sum())


def amb_report(items, rep, music_lufs, music_band):
    print("\nambience (45 s each)        LUFS   ST range   TP dBFS  L/R corr  clicks  1-4k vs music  vs music LU")
    rep["ambience"] = []
    for it in items:
        x, sr = load(AUD / it["file"])
        L = lufs(x, sr)
        st = block_loudness(x[sr * 3:], sr, 3.0, 1.0)
        tp = true_peak(x)
        corr = float(np.corrcoef(x[:, 0], x[:, 1])[0, 1])
        nclick, _ = click_scan(x, sr)
        bd = 10 * np.log10(band_power(x, sr) / music_band + 1e-12)
        r = dict(name=it["name"], lufs=round(L, 2), st_min=round(float(st.min()), 1), st_max=round(float(st.max()), 1),
                 true_peak_dbfs=round(db(tp), 2), lr_corr=round(corr, 3), clicks=nclick, band_vs_music_db=round(float(bd), 1),
                 vs_music_lu=round(L - music_lufs, 1))
        rep["ambience"].append(r)
        print(f"  {it['name']:<24} {L:6.1f}  {st.min():5.1f}..{st.max():5.1f}  {db(tp):7.2f}   {corr:5.2f}    {nclick:4d}    {bd:+6.1f} dB     {L - music_lufs:+5.1f}")
        spectro_png(x, sr, OUT / f"amb_{it['name']}.png", (), it["name"], width=900, height=220)


def steps_report(items, rep):
    print("\nfootstep runs (10 steps, slow then fast)   M-max LUFS  TP dBFS  clicks")
    rep["steps"] = []
    for it in items:
        x, sr = load(AUD / it["file"])
        mom = block_loudness(x, sr, 0.4, 0.05)
        tp = true_peak(x)
        nclick, _ = click_scan(x, sr)
        rep["steps"].append(dict(name=it["name"], momentary_max=round(float(mom.max()), 1), true_peak_dbfs=round(db(tp), 2), clicks=nclick))
        print(f"  {it['name']:<40} {mom.max():7.1f}   {db(tp):6.2f}   {nclick:4d}")


def find_dump():
    p = ROOT / "build" / "test" / "audio" / "dsp48k.wav"
    return p if p.exists() else None


def wii_report(rep, manifest):
    dump = find_dump()
    if not dump:
        print("\nno dolphin dump found (run tools/dtest.py ... --audio-dump)")
        return
    y, sry = load(dump)
    x, srx = load(AUD / "replica.wav")
    print(f"\nwii dump: {dump.name} {sry} hz, {len(y) / sry:.1f} s   native replica: {len(x) / srx:.1f} s")
    # coarse lag on a 1 khz envelope, then exact lag on the waveform around it
    def env(a):
        e = np.abs(a.mean(axis=1))
        return e[: len(e) // 48 * 48].reshape(-1, 48).mean(axis=1)
    ex, ey = env(x[: 60 * srx]), env(y[: 70 * sry])
    c = signal.correlate(ey - ey.mean(), ex - ex.mean(), mode="full", method="fft")
    lag = (np.argmax(c) - (len(ex) - 1)) * 48
    seg = x[10 * srx:14 * srx, 0]
    best, bl = -1, lag
    for L in range(lag - 96, lag + 97):
        if L + 10 * srx < 0:
            continue
        cc = np.dot(seg, y[L + 10 * srx:L + 14 * srx, 0])
        if cc > best:
            best, bl = cc, L
    lag = bl
    print(f"  alignment: dump lags the replica by {lag} frames ({lag / sry * 1000:.1f} ms)")
    marks = {m["kind"]: m for m in manifest["items"] if m["kind"] in ("replica_marks",)}
    sfx_frames = [m for m in manifest["items"] if m["kind"] == "replica_sfx"]
    segs = [(f"music {n}", int((6 * i + 0.5) * srx), int((6 * i + 5.5) * srx))
            for i, n in enumerate(["title", "menu", "paint", "bumper", "toss", "glide", "results", "finale"])]
    if sfx_frames:
        segs.append(("sfx sequence", sfx_frames[0]["frame"], marks["replica_marks"]["loop"]))
        rm = marks["replica_marks"]
        segs.append(("wind loop", rm["loop"], rm.get("amb", rm["busy"])))
        if "amb" in rm:
            # event pitches round to fixed-point increments, so ppc and x86 can drift apart by a
            # sample per second: judge this segment on level and spectrum, not waveform
            segs.append(("ambience tour", rm["amb"], rm["busy"]))
        segs.append(("busy mix", rm["busy"], rm["end"] - srx))
    print("  segment                corr     level diff   spectral diff (mean |dB|, 50 hz-16 khz)")
    out = []
    for name, a, b in segs:
        if lag + b > len(y):
            continue
        xs, ys = x[a:b], y[a + lag:b + lag]
        corr = float(np.corrcoef(xs.ravel(), ys.ravel())[0, 1])
        ld = db(np.sqrt((ys ** 2).mean())) - db(np.sqrt((xs ** 2).mean()))
        f, px = signal.welch(xs.mean(axis=1), srx, nperseg=4096)
        _, py = signal.welch(ys.mean(axis=1), sry, nperseg=4096)
        band = (f > 50) & (f < 16000)
        sd = float(np.mean(np.abs(10 * np.log10((py[band] + 1e-14) / (px[band] + 1e-14)))))
        out.append(dict(segment=name, corr=round(corr, 5), level_diff_db=round(float(ld), 3), spectral_diff_db=round(sd, 3)))
        print(f"  {name:<20} {corr:8.5f}   {ld:+7.3f} dB    {sd:6.3f} dB")
    tail = y[lag + len(x):]
    rep["wii"] = dict(dump=dump.name, rate=sry, seconds=round(len(y) / sry, 2), lag_frames=int(lag), segments=out,
                      peak_dbfs=round(db(np.abs(y).max()), 2), clicks=click_scan(y[lag:lag + len(x)], sry)[0])
    print(f"  dump peak {db(np.abs(y).max()):.2f} dBFS, clicks in aligned region: {rep['wii']['clicks']}")
    spectro_png(y[max(lag, 0):], sry, OUT / "wii_dump.png", (), "dolphin dump")


def stems_report(rep):
    man = json.loads((AUD / "manifest_stems.json").read_text())
    names = ["epiano", "vibes", "marimba", "steelpan", "bell", "nylon", "guitar", "eguitar", "fingerbass", "slapbass",
             "synthbass", "tuba", "brass", "flute", "lead", "pad", "strings", "organ", "timpani", "drums"]
    by = {}
    for it in man["items"]:
        if it["kind"] == "stem":
            by.setdefault(it["song"], []).append(it)
    print("\nstems: part loudness (LUFS over the first loop) and low/mid/high energy split")
    rep["stems"] = {}
    for song, parts in by.items():
        line = []
        for it in parts:
            x, sr = load(AUD / it["file"])
            L = lufs(x, sr)
            m = x.mean(axis=1)
            f, p = signal.welch(m, sr, nperseg=4096)
            tot = p.sum() + 1e-18
            lo, mid, hi = p[f < 250].sum() / tot, p[(f >= 250) & (f < 4000)].sum() / tot, p[f >= 4000].sum() / tot
            line.append((it["part"], names[it["patch"]], L, lo, mid, hi))
        rep["stems"][song] = [dict(part=a, patch=b, lufs=round(c, 1), low=round(d, 2), mid=round(e, 2), high=round(g, 2))
                              for a, b, c, d, e, g in line]
        print(f"  {song}: " + "  ".join(f"{b}:{c:.0f}({d:.0%}/{e:.0%}/{g:.0%})" for _, b, c, d, e, g in line))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--wii", action="store_true")
    ap.add_argument("--stems", action="store_true")
    ap.add_argument("--clean", action="store_true", help="delete the wav renders afterwards (keeps png + json)")
    a = ap.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    man = json.loads((AUD / "manifest_all.json").read_text())
    rep = {"init_ms_host": man["init_ms"], "mem_total": man["mem_total"], "music": [], "sfx": []}
    music = [i for i in man["items"] if i["kind"] == "music"]
    sfx = [i for i in man["items"] if i["kind"] == "sfx"]
    music_report(music, rep)
    ml = float(np.mean([m["lufs"] for m in rep["music"]]))
    print(f"  music loudness spread: {min(m['lufs'] for m in rep['music']):.1f} .. {max(m['lufs'] for m in rep['music']):.1f} LUFS (mean {ml:.1f})")
    sfx_report(sfx, rep, ml)
    amb = [i for i in man["items"] if i["kind"] == "amb"]
    if amb:
        mb = float(np.mean([band_power(*load(AUD / m["file"])) for m in music]))
        amb_report(amb, rep, ml, mb)
        steps_report([i for i in man["items"] if i["kind"] == "steps"], rep)
    if a.wii:
        wii_report(rep, man)
    if a.stems:
        stems_report(rep)
    (OUT / "report.json").write_text(json.dumps(rep, indent=1, default=float))
    print(f"\nreport: {OUT / 'report.json'}")
    if a.clean:
        for p in list(AUD.glob("*.wav")) + list((AUD / "raw").glob("*.wav")) + list((AUD / "stems").glob("*.wav")):
            p.unlink()
        dump = find_dump()
        if dump:
            dump.unlink()


if __name__ == "__main__":
    main()
