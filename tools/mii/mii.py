#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
# Copyright (c) 2026 Sunny Patel. All rights reserved.
"""wii mii records (.mii, 74 bytes) and the console's mii database (RFL_DB.dat).

record layout: wiibrew "Mii data" (field order and widths, cross-checked against the
gen1_wii.ksy kaitai struct in mii2studio). big-endian, bit fields packed msb first.

database layout: wiibrew "/shared2/menu/FaceLib/RFL_DB.dat".
  0x00000  "RNOD", then 100 records of 0x4a bytes (slot 0 at 0x4), zero = empty slot
  0x01cec  20 bytes, unknown (zero)
  0x01d00  "RNHD" mii parade section, contents undocumented (kept byte for byte)
  0x1f1de  u16 crc-16/xmodem (poly 0x1021, init 0) of bytes 0x00000..0x1f1dd, big-endian
  0x1f1e0  tables outside the crc; a console's own file runs on to 0xbe6c0

  python tools/mii/mii.py decode some.mii            # json of one record
  python tools/mii/mii.py decode RFL_DB.dat          # json of every used slot + crc check
  python tools/mii/mii.py encode mii.json -o x.mii   # json object (decode's shape) -> record
  python tools/mii/mii.py --selftest
"""
import argparse, json, sys

RECORD = 0x4A
DB_SIZE = 0x1F1E0        # up to and including the crc
DB_FILE = 0xBE6C0        # what a console stores
DB_SLOTS = 100
DB_SLOT0 = 0x4
DB_PARADE = 0x1D00
DB_CRC = 0x1F1DE

# (name, bits, max, policy) in record order. policy: "reject" = the wii hides a mii with this
# out of range, "clamp" = harmless placement/size values forced into range on import.
# "_u*" fields are unknown bits, kept so a record survives decode -> encode byte for byte
FIELDS = [
    ("invalid", 1, 0, "reject"), ("female", 1, 1, ""), ("birth_month", 4, 12, "clamp"),
    ("birth_day", 5, 31, "clamp"), ("fav_color", 4, 11, "reject"), ("favorite", 1, 1, ""),
    ("name", 160, None, ""),
    ("height", 8, 127, "clamp"), ("weight", 8, 127, "clamp"),
    ("mii_id", 32, None, ""), ("system_id", 32, None, ""),
    ("face_shape", 3, 7, ""), ("skin", 3, 5, "reject"), ("facial_feature", 4, 11, "reject"),
    ("_u2", 3, None, ""), ("mingle_off", 1, 1, ""), ("_u3", 1, None, ""), ("downloaded", 1, 1, ""),
    ("hair_type", 7, 71, "reject"), ("hair_color", 3, 7, ""), ("hair_part", 1, 1, ""), ("_u4", 5, None, ""),
    ("brow_type", 5, 23, "reject"), ("_u5", 1, None, ""), ("brow_rot", 4, 11, "clamp"), ("_u6", 6, None, ""),
    ("brow_color", 3, 7, ""), ("brow_size", 4, 8, "clamp"), ("brow_y", 5, 18, "clamp"), ("brow_x", 4, 12, "clamp"),
    ("eye_type", 6, 47, "reject"), ("_u7", 2, None, ""), ("eye_rot", 3, 7, ""), ("eye_y", 5, 18, "clamp"),
    ("eye_color", 3, 5, "reject"), ("_u8", 1, None, ""), ("eye_size", 3, 7, ""), ("eye_x", 4, 12, "clamp"),
    ("_u9", 5, None, ""),
    ("nose_type", 4, 11, "reject"), ("nose_size", 4, 8, "clamp"), ("nose_y", 5, 18, "clamp"), ("_u10", 3, None, ""),
    ("lip_type", 5, 23, "reject"), ("lip_color", 2, 2, "reject"), ("lip_size", 4, 8, "clamp"), ("lip_y", 5, 18, "clamp"),
    ("glasses_type", 4, 8, "reject"), ("glasses_color", 3, 5, "reject"), ("_u11", 1, None, ""),
    ("glasses_size", 3, 7, ""), ("glasses_y", 5, 20, "clamp"),
    ("mustache", 2, 3, ""), ("beard", 2, 3, ""), ("facial_hair_color", 3, 7, ""), ("mustache_size", 4, 8, "clamp"),
    ("mustache_y", 5, 16, "clamp"),
    ("mole", 1, 1, ""), ("mole_size", 4, 8, "clamp"), ("mole_y", 5, 30, "clamp"), ("mole_x", 5, 16, "clamp"),
    ("_u12", 1, None, ""),
    ("creator", 160, None, ""),
]
assert sum(f[1] for f in FIELDS) == RECORD * 8

# lower bounds that are not zero (wiibrew: brow vertical position 3..18)
FIELD_MIN = {"brow_y": 3}

# the mii channel's defaults for a fresh male mii, used to fill fields a json entry leaves out
DEFAULTS = {
    "invalid": 0, "female": 0, "birth_month": 0, "birth_day": 0, "fav_color": 0, "favorite": 0,
    "name": "", "height": 64, "weight": 64, "mii_id": 0x80000000, "system_id": 0,
    "face_shape": 0, "skin": 0, "facial_feature": 0, "mingle_off": 0, "downloaded": 0,
    "hair_type": 33, "hair_color": 1, "hair_part": 0,
    "brow_type": 6, "brow_rot": 6, "brow_color": 1, "brow_size": 4, "brow_y": 10, "brow_x": 2,
    "eye_type": 2, "eye_rot": 4, "eye_y": 12, "eye_color": 0, "eye_size": 4, "eye_x": 2,
    "nose_type": 1, "nose_size": 4, "nose_y": 9,
    "lip_type": 23, "lip_color": 0, "lip_size": 4, "lip_y": 13,
    "glasses_type": 0, "glasses_color": 0, "glasses_size": 4, "glasses_y": 10,
    "mustache": 0, "beard": 0, "facial_hair_color": 0, "mustache_size": 4, "mustache_y": 10,
    "mole": 0, "mole_size": 4, "mole_y": 20, "mole_x": 2, "creator": "",
}


def _get_bits(data: bytes, pos: int, n: int) -> int:
    v = 0
    for i in range(n):
        at = pos + i
        v = (v << 1) | ((data[at >> 3] >> (7 - (at & 7))) & 1)
    return v


def _put_bits(buf: bytearray, pos: int, n: int, v: int):
    if v < 0 or v >> n:
        raise ValueError(f"value {v} does not fit in {n} bits")
    for i in range(n):
        at = pos + i
        bit = (v >> (n - 1 - i)) & 1
        mask = 0x80 >> (at & 7)
        buf[at >> 3] = (buf[at >> 3] | mask) if bit else (buf[at >> 3] & ~mask)


def _decode_name(raw: bytes):
    units = [int.from_bytes(raw[i:i + 2], "big") for i in range(0, 20, 2)]
    n = units.index(0) if 0 in units else 10
    text = raw[:n * 2].decode("utf-16-be", errors="surrogatepass")
    tail = raw[n * 2:]
    return text, (raw.hex() if any(tail) else None)


def _encode_name(text: str) -> bytes:
    b = text.encode("utf-16-be", errors="surrogatepass")
    if len(b) > 20:
        raise ValueError(f"name {text!r} is longer than 10 utf-16 units")
    return b + bytes(20 - len(b))


def decode(rec: bytes) -> dict:
    """one 74-byte record -> dict of every field (names as text, unknown bits included)."""
    if len(rec) != RECORD:
        raise ValueError(f"a mii record is {RECORD} bytes, got {len(rec)}")
    out, pos = {}, 0
    for name, bits, _, _ in FIELDS:
        if name in ("name", "creator"):
            text, raw = _decode_name(rec[pos >> 3:(pos >> 3) + 20])
            out[name] = text
            if raw:
                out[name + "_raw"] = raw
        else:
            out[name] = _get_bits(rec, pos, bits)
        pos += bits
    return out


def encode(m: dict) -> bytes:
    """dict (decode's shape; missing fields take DEFAULTS) -> 74-byte record."""
    unknown = set(m) - {f[0] for f in FIELDS} - {"name_raw", "creator_raw", "slot", "note", "file"}
    if unknown:
        raise ValueError(f"unknown mii fields: {sorted(unknown)}")
    buf, pos = bytearray(RECORD), 0
    for name, bits, _, _ in FIELDS:
        v = m.get(name, DEFAULTS.get(name, 0))
        if name in ("name", "creator"):
            raw = bytes.fromhex(m[name + "_raw"]) if m.get(name + "_raw") else _encode_name(v)
            buf[pos >> 3:(pos >> 3) + 20] = raw
        else:
            _put_bits(buf, pos, bits, int(v))
        pos += bits
    return bytes(buf)


def problems(m: dict) -> list:
    """fields outside the documented ranges, as (field, value, policy)."""
    out = []
    for name, _, hi, policy in FIELDS:
        if hi is None or not policy:
            continue
        v = m[name]
        if v > hi or v < FIELD_MIN.get(name, 0):
            out.append((name, v, policy))
    return out


def crc16(data: bytes) -> int:
    """crc-16/xmodem: poly 0x1021, init 0, no reflection (wiibrew "Mii data", block format)."""
    crc = 0
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else (crc << 1)
            crc &= 0xFFFF
    return crc


def crc16_wiibrew(data: bytes) -> int:
    """the java routine on wiibrew, transcribed: shift message bits in, then 16 zero bits."""
    crc = 0
    for byte in data:
        for bit in range(7, -1, -1):
            crc = ((crc << 1) | ((byte >> bit) & 1)) ^ (0x1021 if crc & 0x8000 else 0)
    for _ in range(16):
        crc = (crc << 1) ^ (0x1021 if crc & 0x8000 else 0)
    return crc & 0xFFFF


def db_decode(data: bytes) -> dict:
    """RFL_DB.dat -> {"magic_ok", "size_ok", "crc_ok", "crc", "slots": {index: dict}, "parade": bytes}."""
    out = {"size": len(data), "size_ok": len(data) >= DB_SIZE, "magic_ok": data[:4] == b"RNOD",
           "crc_ok": False, "crc": None, "slots": {}, "gap": b"", "parade": b""}
    if len(data) >= DB_SIZE:
        out["crc"] = int.from_bytes(data[DB_CRC:DB_CRC + 2], "big")
        out["crc_ok"] = out["crc"] == crc16(data[:DB_CRC])
    for i in range(DB_SLOTS):
        rec = data[DB_SLOT0 + i * RECORD:DB_SLOT0 + (i + 1) * RECORD]
        if len(rec) == RECORD and any(rec):
            out["slots"][i] = decode(rec)
    out["gap"] = data[DB_SLOT0 + DB_SLOTS * RECORD:DB_PARADE]
    out["parade"] = data[DB_PARADE:DB_CRC]
    return out


def db_encode(slots: dict, parade: bytes = None, gap: bytes = None) -> bytes:
    """{slot index: mii dict or 74 bytes} -> a full RFL_DB.dat with a valid crc."""
    buf = bytearray(DB_SIZE)
    buf[0:4] = b"RNOD"
    for i, m in slots.items():
        if not 0 <= i < DB_SLOTS:
            raise ValueError(f"slot {i} outside 0..{DB_SLOTS - 1}")
        rec = m if isinstance(m, (bytes, bytearray)) else encode(m)
        buf[DB_SLOT0 + i * RECORD:DB_SLOT0 + (i + 1) * RECORD] = rec
    if gap:
        buf[DB_SLOT0 + DB_SLOTS * RECORD:DB_PARADE] = gap
    if parade:
        buf[DB_PARADE:DB_CRC] = parade
    else:
        buf[DB_PARADE:DB_PARADE + 4] = b"RNHD"
    buf[DB_CRC:DB_CRC + 2] = crc16(bytes(buf[:DB_CRC])).to_bytes(2, "big")
    return bytes(buf)


def selftest() -> int:
    fails = []

    def check(cond, what):
        if not cond:
            fails.append(what)

    # published check value of crc-16/xmodem, and wiibrew's routine computing the same crc
    check(crc16(b"123456789") == 0x31C3, "crc16 check value")
    import random
    rng = random.Random(7)
    for n in (0, 1, 2, 75, 750, 4096):
        blob = bytes(rng.randrange(256) for _ in range(n))
        check(crc16(blob) == crc16_wiibrew(blob), f"crc16 == wiibrew routine on {n} bytes")
    # every field at 0, at its max and with random bits survives encode -> decode -> encode
    for trial in range(200):
        rec = bytes(rng.randrange(256) for _ in range(RECORD)) if trial else bytes(RECORD)
        m = decode(rec)
        check(encode(m) == rec, f"random record {trial} round trips")
    m = dict(DEFAULTS, name="Zoë", creator="さくら")
    rec = encode(m)
    check(decode(rec)["name"] == "Zoë" and decode(rec)["creator"] == "さくら", "utf-16 names round trip")
    check(rec[2:8] == bytes([0, 0x5A, 0, 0x6F, 0, 0xEB]), "name is utf-16 big-endian at 0x02")
    one = encode(dict(DEFAULTS, female=1))
    check(one[0] == 0x40, "female is bit 14 of the first u16")
    check(encode(dict(DEFAULTS, mole_x=16))[0x35] == 0x20, "mole x sits in bits 1..5 of 0x35")
    check(encode(dict(DEFAULTS, hair_type=71, hair_color=0))[0x22] == 71 << 1, "hair type is the top 7 bits of 0x22")
    check(encode(dict(DEFAULTS, height=127))[0x16] == 127, "height at 0x16")
    db = db_encode({0: m, 2: dict(DEFAULTS, name="Kai")})
    d = db_decode(db)
    check(len(db) == DB_SIZE and d["crc_ok"] and d["magic_ok"], "database crc and magic")
    check(sorted(d["slots"]) == [0, 2] and d["slots"][2]["name"] == "Kai", "database slots")
    check(db[DB_PARADE:DB_PARADE + 4] == b"RNHD", "parade magic at 0x1d00")
    check(db_encode(d["slots"], d["parade"], d["gap"]) == db, "database round trips")
    bad = bytearray(db)
    bad[100] ^= 1
    check(not db_decode(bytes(bad))["crc_ok"], "one flipped bit fails the crc")
    for f in fails:
        print("FAIL:", f)
    print(f"mii selftest: {'PASS' if not fails else 'FAIL'} ({len(fails)} failures)")
    return 1 if fails else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", nargs="?", choices=["decode", "encode"])
    ap.add_argument("file", nargs="?")
    ap.add_argument("-o", "--out")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", errors="backslashreplace")   # a damaged name can hold half a character
    if a.selftest:
        sys.exit(selftest())
    if a.cmd == "decode":
        data = open(a.file, "rb").read()
        if len(data) == RECORD:
            print(json.dumps(decode(data), ensure_ascii=False, indent=1))
        else:
            d = db_decode(data)
            print(json.dumps({"size": d["size"], "size_ok": d["size_ok"], "magic_ok": d["magic_ok"],
                              "crc_ok": d["crc_ok"], "crc": d["crc"],
                              "slots": {str(k): v for k, v in d["slots"].items()}}, ensure_ascii=False, indent=1))
    elif a.cmd == "encode":
        rec = encode(json.load(open(a.file, encoding="utf-8")))
        open(a.out, "wb").write(rec)
    else:
        ap.print_help()


if __name__ == "__main__":
    main()
