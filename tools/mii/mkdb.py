#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
"""writes test mii databases (RFL_DB.dat images) from tools/mii/miis.json.

  python tools/mii/mkdb.py                 # -> build/mii/*.dat, *.expect.json, sunny.mii
  python tools/dtest.py build/pebble-isle.dol mode=miitest --mii-db build/mii/normal.dat

databases: normal (miis.json), empty (no miis), full (all 100 slots), hostile (valid crc,
records built to break a parser), badcrc, short (cut mid-record), long (as a console stores it),
ff (every byte 0xff). each <db>.expect.json holds the status, count and per-slot fields the
game must log; dtest.py checks the log against it.
"""
import argparse, json, random, sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mii  # noqa: E402

HERE = Path(__file__).resolve().parent


def accepted(rec: bytes):
    """what the game's importer must make of one slot: None, or the clamped field dict (mii_import.c rules)."""
    if not any(rec):
        return None
    m = mii.decode(rec)
    for name, _, hi, policy in mii.FIELDS:
        if hi is None or not policy:
            continue
        lo = mii.FIELD_MIN.get(name, 0)
        if lo <= m[name] <= hi:
            continue
        if policy == "reject":
            return None
        m[name] = min(max(m[name], lo), hi)
    if (m["mii_id"] == 0 and m["system_id"] == 0) or m["mii_id"] & 0x20000000:
        return None
    return m


def game_fields(m: dict) -> list:
    """the f= list the game logs: every narrow field in record order, wide ones as 0."""
    return [0 if bits >= 32 else m[name] for name, bits, _, _ in mii.FIELDS]


def ascii_name(m: dict, slot: int, expect: dict) -> str:
    if slot in expect:
        return expect[slot]
    n = m["name"].strip()
    if not n:
        return f"Mii {slot + 1}"
    if not all(0x20 <= ord(c) < 0x7F for c in n):
        raise SystemExit(f"slot {slot}: name {n!r} is not ascii, give it an expect_name")
    return n


def expectation(db: bytes, status: str, names: dict) -> dict:
    slots = {}
    if status == "ok":
        for i in range(mii.DB_SLOTS):
            m = accepted(db[mii.DB_SLOT0 + i * mii.RECORD:mii.DB_SLOT0 + (i + 1) * mii.RECORD])
            if m:
                slots[str(i)] = {"name": ascii_name(m, i, names), "f": game_fields(m)}
    return {"status": status, "count": len(slots), "slots": slots}


def full_cast() -> dict:
    """100 miis that between them use every hair, eye, brow, lip, nose, face and colour."""
    out = {}
    for i in range(mii.DB_SLOTS):
        out[i] = dict(mii.DEFAULTS, name=f"Cast {i + 1}", mii_id=0x89D50100 + i, system_id=0x5E1A1E00,
                      female=i % 2, favorite=int(i % 10 == 0), fav_color=i % 12, height=(i * 37) % 128,
                      weight=(i * 53) % 128, face_shape=i % 8, skin=i % 6, facial_feature=i % 12,
                      hair_type=i % 72, hair_color=(i * 3) % 8, hair_part=(i // 3) % 2,
                      brow_type=(i * 5) % 24, brow_color=(i * 3) % 8, eye_type=(i * 7) % 48, eye_color=i % 6,
                      nose_type=i % 12, lip_type=(i * 11) % 24, lip_color=i % 3,
                      glasses_type=i % 9 if i % 3 == 0 else 0, glasses_color=i % 6,
                      mustache=i % 4 if i % 2 == 0 else 0, beard=(i // 2) % 4 if i % 2 == 0 else 0,
                      facial_hair_color=(i * 3) % 8, mole=int(i % 7 == 0))
    return out


def hostile() -> tuple:
    """valid size, magic and crc, so only the per-record checks stand between it and the game."""
    rng = random.Random(1337)
    base = dict(mii.DEFAULTS, mii_id=0x89D50200, system_id=0x5E1A1E00)
    slots, names = {}, {}
    slots[0] = b"\xff" * mii.RECORD                                          # invalid bit set
    allones = bytearray(b"\xff" * mii.RECORD)
    allones[0] &= 0x7F
    slots[1] = bytes(allones)                                               # every part out of range
    raw = bytearray(mii.encode(dict(base, name="Clampy", mii_id=0x89D50202)))
    for f in ("brow_rot", "brow_size", "brow_y", "brow_x", "eye_y", "eye_x", "nose_size", "nose_y", "lip_size",
              "lip_y", "glasses_y", "mustache_size", "mustache_y", "mole_size", "mole_y", "mole_x", "birth_month",
              "birth_day", "height", "weight"):
        pos = sum(b for n, b, _, _ in mii.FIELDS[:[x[0] for x in mii.FIELDS].index(f)])
        bits = dict((n, b) for n, b, _, _ in mii.FIELDS)[f]
        mii._put_bits(raw, pos, bits, (1 << bits) - 1)
    slots[2] = bytes(raw)                                                   # placement maxed out: clamps
    slots[3] = mii.encode(dict(base, name="Deleted", mii_id=0xA9D50203))     # "delete me" id bit
    slots[4] = mii.encode(dict(base, name="NoId", mii_id=0, system_id=0))    # free slot with leftovers
    name5 = b"".join(u.to_bytes(2, "big") for u in (1, ord("B"), 0x0A, ord("o"), 0xD800, ord("b"), 0xFFFF, 0, 0, 0))
    slots[5] = mii.encode(dict(base, name_raw=name5.hex(), mii_id=0x89D50205))
    names[5] = "Bob"                                                         # control chars, lone surrogate
    slots[6] = mii.encode(dict(base, name="ABCDEFGHIJ", mii_id=0x89D50206))  # no terminator
    slots[7] = mii.encode(dict(base, name="          ", mii_id=0x89D50207))
    names[7] = "Mii 8"
    slots[8] = mii.encode(dict(base, name="Hair72", mii_id=0x89D50208, hair_type=72))
    slots[9] = mii.encode(dict(base, name="Eye6", mii_id=0x89D50209, eye_color=6))
    slots[10] = mii.encode(dict(base, name="Lip3", mii_id=0x89D5020A, lip_color=3))
    for i in range(11, 60):                                                 # noise with a readable name
        rec = bytearray(rng.randrange(256) for _ in range(mii.RECORD))
        rec[0] &= 0x7F
        rec[0x18] &= 0xDF
        rec[2:22] = mii._encode_name(f"Rnd{i}")
        if i % 2:
            # random everywhere except the part numbers, which are put in range so the record lands
            pos = 0
            for n, bits, hi, policy in mii.FIELDS:
                if policy == "reject" and n != "invalid":
                    mii._put_bits(rec, pos, bits, rng.randrange(hi + 1))
                pos += bits
        slots[i] = bytes(rec)
    slots[98] = mii.encode(dict(base, name="山さくら", mii_id=0x89D50262))
    names[98] = "Sakura"
    slots[99] = mii.encode(dict(base, name="Survivor", mii_id=0x89D50263))
    return slots, names


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--json", default=str(HERE / "miis.json"))
    ap.add_argument("--out", default="build/mii")
    a = ap.parse_args()
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)

    spec = json.load(open(a.json, encoding="utf-8"))["miis"]
    slots = {m["slot"]: m for m in spec}
    names = {m["slot"]: m["expect_name"] for m in spec if "expect_name" in m}
    clean = {i: {k: v for k, v in m.items() if k not in ("expect_name",)} for i, m in slots.items()}
    normal = mii.db_encode(clean)
    for m in spec:
        if m.get("file"):
            rec = mii.encode({k: v for k, v in m.items() if k != "expect_name"})
            (out / m["file"]).write_bytes(rec)
            committed = HERE / m["file"]
            if committed.exists() and committed.read_bytes() != rec:
                sys.exit(f"{committed} is out of date with miis.json")

    bad = bytearray(normal)
    bad[mii.DB_CRC] ^= 0x5A
    hs, hnames = hostile()
    gap = bytes([0xA5]) * (mii.DB_PARADE - mii.DB_SLOT0 - mii.DB_SLOTS * mii.RECORD)
    parade = b"RNHD" + bytes(random.Random(5).randrange(256) for _ in range(mii.DB_CRC - mii.DB_PARADE - 4))
    dbs = {
        "normal": (normal, "ok", names),
        "empty": (mii.db_encode({}), "ok", {}),
        "full": (mii.db_encode(full_cast()), "ok", {}),
        "hostile": (mii.db_encode(hs, parade=parade, gap=gap), "ok", hnames),
        "badcrc": (bytes(bad), "bad_crc", {}),
        "short": (normal[:0x1000], "bad_size", {}),
        "long": (normal + b"\x5a" * (mii.DB_FILE - mii.DB_SIZE), "ok", names),
        "ff": (b"\xff" * mii.DB_SIZE, "bad_magic", {}),
    }
    for name, (data, status, nm) in dbs.items():
        (out / f"{name}.dat").write_bytes(data)
        exp = expectation(data, status, nm)
        (out / f"{name}.expect.json").write_text(json.dumps(exp, ensure_ascii=False, indent=1), encoding="utf-8")
        print(f"{name:8} {len(data):6} bytes  {status:9} {exp['count']:3} miis")


if __name__ == "__main__":
    main()
