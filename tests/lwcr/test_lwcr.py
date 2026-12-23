#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Test xnu/sandbox/kern_pie_lwcr.c (code requirements) on the build computer: python3 tests/lwcr/test_lwcr.py"""
import ctypes as C, os, random, subprocess, sys, tempfile

here = os.path.dirname(os.path.abspath(__file__))
tmp = tempfile.mkdtemp()
lib = tmp + "/lwcr.so"
subprocess.run(["gcc", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover", "-shared", "-fPIC", "-O1",
                "-o", lib, here + "/../../xnu/sandbox/kern_pie_lwcr.c"], check=True)
check = C.CDLL(lib).pie_lwcr_check


def tlv(tag, b):
    n = len(b)
    return bytes([tag]) + (bytes([n]) if n < 128 else bytes([0x82]) + n.to_bytes(2, "big")) + b


def enc(v):
    if isinstance(v, bool):
        return tlv(1, b"\xff" if v else b"\0")
    if isinstance(v, int):
        return tlv(2, v.to_bytes(v.bit_length() // 8 + 1, "big", signed=True))
    if isinstance(v, str):
        return tlv(0x0C, v.encode())
    if isinstance(v, bytes):
        return tlv(4, v)
    if isinstance(v, list):
        return tlv(0x30, b"".join(map(enc, v)))
    return tlv(0xB0, b"".join(tlv(0x30, enc(k) + enc(x)) for k, x in v.items()))


def top(d):
    return tlv(0x70, enc(1) + enc(d))


class Target(C.Structure):
    _fields_ = [("signing_id", C.c_char_p), ("team", C.c_char_p), ("caller_team", C.c_char_p), ("cdhash", C.c_char_p),
                ("ent", C.c_char_p), ("ent_size", C.c_size_t), ("platform", C.c_int64), ("category", C.c_int64),
                ("cs_flags", C.c_int64), ("sip", C.c_bool), ("system_volume", C.c_bool), ("init", C.c_bool)]


ent = top({"com.apple.a": True, "com.apple.off": False, "group": ["x.one", "x.two"], "name": "dock", "n": 7, "sub": {"deep": ["q"]}})
dock = Target(b"com.apple.dock", None, None, b"\x05" * 20, ent, len(ent), 26, 1, 0x4000001, True, True, False)
other = Target(b"org.example", b"TEAM", b"TEAM", b"\x06" * 20, None, 0, 0, 10, 1, False, False, False)
MATCH, NO, INVALID = 0, 1, 2


def ask(t, reqs, raw=None):
    b = raw if raw is not None else top({"vers": 1, "comp": 1, "ccat": 0, "reqs": reqs})
    why = C.c_char_p()
    return check(C.byref(t), b, C.c_size_t(len(b)), C.byref(why))


q = lambda *ops: {"entitlements": {"$query": [list(o) for o in ops]}}
cases = [
    (dock, q((1, "com.apple.a")), MATCH), (dock, q((1, "com.apple.b")), NO), (other, q((1, "com.apple.a")), NO),
    (dock, q((1, "com.apple.a"), (5, True)), MATCH), (dock, q((1, "com.apple.off"), (5, True)), NO),
    (dock, q((1, "com.apple.off"), (5, False)), MATCH), (dock, q((1, "name"), (3, "dock")), MATCH), (dock, q((1, "name"), (3, "doc")), NO),
    (dock, q((1, "name"), (4, "do")), MATCH), (dock, q((1, "group"), (6, "x.two")), MATCH), (dock, q((1, "group"), (6, "x")), NO),
    (dock, q((1, "group"), (8, "x.")), MATCH), (dock, q((1, "group"), (2, 1), (3, "x.two")), MATCH), (dock, q((1, "group"), (2, 2)), NO),
    (dock, q((1, "n"), (7, 7)), MATCH), (dock, q((1, "n"), (7, 8)), NO), (dock, q((1, "n"), (10, 7)), MATCH), (dock, q((1, "n"), (11, 3)), MATCH),
    (dock, q((1, "sub"), (1, "deep"), (6, "q")), MATCH), (dock, q((1 | 1 << 62, "com.apple.a")), MATCH), (dock, q((9, "com.apple.")), MATCH),
    (dock, q((99, "x")), INVALID), (dock, {"entitlements": True}, INVALID),
    (dock, {"signing-identifier": "com.apple.dock", "validation-category": {"$in": [1]}}, MATCH),
    (dock, {"signing-identifier": "com.apple.finder", "validation-category": {"$in": [1]}}, NO),
    (other, {"validation-category": {"$in": [1, 2, 3]}}, NO),
    (other, {"team-identifier-for-current-process": True}, MATCH), (dock, {"team-identifier-for-current-process": True}, NO),
    (other, {"team-identifier": "TEAM"}, MATCH), (dock, {"team-identifier": "TEAM"}, NO),
    (dock, {"cdhash": b"\x05" * 20}, MATCH), (dock, {"cdhash": b"\x05" * 19}, NO), (dock, {"cdhash": {"$in": [b"\x06" * 20, b"\x05" * 20]}}, MATCH),
    (dock, {"$or": {"team-identifier": "TEAM", "is-sip-protected": True}}, MATCH), (other, {"$or": {"team-identifier": "T", "is-sip-protected": True}}, NO),
    (dock, {"$and": {"on-system-volume": True, "is-init-proc": False}}, MATCH),
    (dock, {"$or-array": [["signing-identifier", "a"], ["$and", {"signing-identifier": "com.apple.dock"}]]}, MATCH),
    (dock, {"$and-array": [["signing-identifier", "com.apple.dock"], ["platform-identifier", {"$gte": 27}]]}, NO),
    (dock, {"platform-identifier": {"$lt": 27}}, MATCH), (dock, {"code-signing-flags": {"$flag-check": 0x4000000}}, MATCH),
    (dock, {"code-signing-flags": {"$flag-check": 0x2}}, NO),
    (dock, {"brand-new-fact": 1}, NO), (dock, {"$optional": {"brand-new-fact": 1}}, MATCH), (dock, {"$optional": {"platform-identifier": 1}}, NO),
    (dock, {"$new": 1}, NO), (dock, {}, INVALID),
]
bad = [(i, r, want) for i, (t, reqs, want) in enumerate(cases) if (r := ask(t, reqs)) != want]
deep = {"is-sip-protected": True}
for _ in range(30):
    deep = {"$and": deep}
if ask(dock, deep) != INVALID:
    bad.append("depth")
if ask(dock, None, top({"vers": 1, "comp": 2, "reqs": {"is-sip-protected": True}})) != INVALID:
    bad.append("a newer format")
# Damaged input: never "matches" by accident for a requirement that cannot be met, never outside the buffer (the copy is exact)
good = top({"vers": 1, "comp": 1, "ccat": 0, "reqs": {"signing-identifier": "nobody", "$or": {"cdhash": {"$in": [b"1" * 20]}, **q((1, "group"), (6, "zz"))}}})
rnd = random.Random(1)
for _ in range(200000):
    b = bytearray(good[:rnd.randrange(1, len(good) + 1)] if rnd.random() < 0.3 else good)
    for _ in range(rnd.randrange(1, 4)):
        b[rnd.randrange(len(b))] = rnd.randrange(256)
    ask(dock, None, bytes(b))
print("FAIL" if bad else "PASS", f"{len(cases) + 2} requirements, 200000 damaged ones", bad or "")
sys.exit(bool(bad))
