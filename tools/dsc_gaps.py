#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Instructions in the owner's dyld shared cache that the Cortex-A72 does not have.

    dsc_gaps.py CACHE_DIR [--all]    how often each group occurs, and in which images most

Without --all: only what the kernel does not emulate either (xnu/a72, patch 0003). Needs numpy.

The groups are written down by hand from the ARM ARM (what came after ARMv8.0-A), so a group that is missing here
is not found (and an instruction only emulated in part is not noticed); tools/m12_census.py asks LLVM's tables instead, but needs hours for a whole cache. Data between
functions looks like code now and then: a few hits in many images mean nothing. Only counts are printed.
"""
import collections, concurrent.futures, glob, mmap, struct, sys
import numpy as np

MISC_ALL = {(0, 0, 0x1a): "fcvtns", (0, 0, 0x1b): "fcvtms", (0, 0, 0x1c): "fcvtas", (0, 1, 0x1a): "fcvtps",
            (0, 1, 0x1d): "frecpe", (1, 0, 0x1a): "fcvtnu", (1, 0, 0x1b): "fcvtmu", (1, 0, 0x1c): "fcvtau",
            (1, 1, 0x1a): "fcvtpu", (1, 1, 0x1d): "frsqrte", (0, 1, 0x1f): "frecpx",
            (0, 1, 0x0f): "fabs", (1, 1, 0x0f): "fneg", (1, 1, 0x1f): "fsqrt", (0, 0, 0x18): "frintn",
            (0, 0, 0x19): "frintm", (0, 1, 0x18): "frintp", (0, 1, 0x19): "frintz", (1, 0, 0x18): "frinta",
            (1, 0, 0x19): "frintx", (1, 1, 0x19): "frinti", (0, 0, 0x1d): "scvtf", (1, 0, 0x1d): "ucvtf",
            (0, 1, 0x1b): "fcvtzs", (1, 1, 0x1b): "fcvtzu", (0, 1, 0x0c): "fcmgt0", (0, 1, 0x0d): "fcmeq0",
            (0, 1, 0x0e): "fcmlt0", (1, 1, 0x0c): "fcmge0", (1, 1, 0x0d): "fcmle0"}
P = []                                          # name, mask, value
for o, n in ((1, "fmla"), (5, "fmls"), (9, "fmul")):
    P.append((f"fp16 {n} scalar by element", 0xFFC0F400, 0x5F000000 | o << 12))
P.append(("fp16 fmulx scalar by element", 0xFFC0F400, 0x7F009000))
for n, v in (("faddp", 0x5E30D800), ("fmaxnmp", 0x5E30C800), ("fmaxp", 0x5E30F800), ("fminnmp", 0x5EB0C800), ("fminp", 0x5EB0F800)):
    P.append((f"fp16 {n} scalar pair", 0xFFFFFC00, v))
for n, v in (("fmaxnmv", 0x0E30C800), ("fmaxv", 0x0E30F800), ("fminnmv", 0x0EB0C800), ("fminv", 0x0EB0F800)):
    P.append((f"fp16 {n}", 0xBFFFFC00, v))
for (u, a, o), n in MISC_ALL.items():
    v = u << 29 | a << 23 | o << 12
    P.append((f"fp16 {n} scalar misc", 0xFFFFFC00, 0x5E780800 | v))
    if n != "frecpx":
        P.append((f"fp16 {n} vector", 0xBFFFFC00, 0x0E780800 | v))
P += [("fp16 fixed point to scalar", 0x7FFE0000, 0x1EC20000), ("fp16 fixed point from scalar", 0x7FFE0000, 0x1ED80000)]
for r, o, n in ((0, 0, "fcvtns"), (0, 1, "fcvtnu"), (0, 4, "fcvtas"), (0, 5, "fcvtau"), (1, 0, "fcvtps"), (1, 1, "fcvtpu"),
                (2, 0, "fcvtms"), (2, 1, "fcvtmu")):
    P.append((f"fp16 {n} to register", 0x7FFFFC00, 0x1EE00000 | r << 19 | o << 16))
P += [("fp16 scvtf vector #fbits", 0x9FF0FC00, 0x0F10E400), ("fp16 fcvtz vector #fbits", 0x9FF0FC00, 0x0F10FC00),
      ("fp16 scvtf scalar #fbits", 0xDFF0FC00, 0x5F10E400), ("fp16 fcvtz scalar #fbits", 0xDFF0FC00, 0x5F10FC00),
      ("fp16 fmov vector #imm", 0xBFF8FC00, 0x0F00FC00),
      ("fhm fmlal", 0xBFE0FC00, 0x0E20EC00), ("fhm fmlal2", 0xBFE0FC00, 0x2E20CC00), ("fhm fmlsl", 0xBFE0FC00, 0x0EA0EC00),
      ("fhm fmlsl2", 0xBFE0FC00, 0x2EA0CC00), ("fhm fmlal element", 0xBFC0F400, 0x0F800000),
      ("fhm fmlsl element", 0xBFC0F400, 0x0F804000), ("fhm fmlal2 element", 0xBFC0F400, 0x2F808000),
      ("fhm fmlsl2 element", 0xBFC0F400, 0x2F80C000),
      ("dotprod vector", 0x9FE0FC00, 0x0E809400), ("dotprod element", 0x9FC0F400, 0x0F80E000),
      ("rdm vector", 0xBF20F400, 0x2E008400), ("rdm scalar", 0xFF20F400, 0x7E008400),
      ("rdm element", 0xBF00D400, 0x2F00D000), ("rdm scalar element", 0xFF00D400, 0x7F00D000),
      ("frint32/64 scalar", 0xFFBE7C00, 0x1E284000), ("frint32/64 vector", 0x9FBFEC00, 0x0E21E800), ("fcmla by element", 0xBF009400, 0x2F001000),
      ("cfinv", 0xFFFFFFFF, 0xD500401F), ("xaflag", 0xFFFFFFFF, 0xD500403F), ("axflag", 0xFFFFFFFF, 0xD500405F),
      ("rmif", 0xFFE07C10, 0xBA000400), ("setf8/16", 0xFFFFBC1F, 0x3A00080D),
      ("sha512h/h2/su1", 0xFFE0F000, 0xCE608000), ("sha512su0", 0xFFFFFC00, 0xCEC08000), ("eor3", 0xFFE08000, 0xCE000000),
      ("bcax", 0xFFE08000, 0xCE200000), ("rax1", 0xFFE0FC00, 0xCE608C00), ("xar", 0xFFE00000, 0xCE800000),
      # not in the M1, so programs have to ask first (hw.optional.arm.FEAT_...): not emulated
      ("i8mm mmla", 0x9FE0F400, 0x0E80A400), ("i8mm usdot", 0xBFE0FC00, 0x0E809C00), ("bf16", 0xBFE0FC00, 0x2E40FC00),
      ("rcpc2 ldapur/stlur, offset not 0", 0x3F200C00, 0x19000000), ("wfet/wfit", 0xFFFFFFC0, 0xD5031000)]

NOT_EMULATED = ("i8mm", "bf16", "wfet")
ALL = "--all" in sys.argv


def work(job):
    path, off, size, addr = job
    with open(path, "rb") as f:
        m = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
        a = np.frombuffer(m, dtype="<u4", count=size // 4, offset=off)
        out = []
        for k, (n, mask, v) in enumerate(P):
            if not ALL and not n.startswith(NOT_EMULATED):
                continue
            hit = (a & np.uint32(mask)) == np.uint32(v)
            if n.startswith("rcpc2"):
                hit &= (a & np.uint32(0x1FF000)) != 0
            out += [(k, addr + 4 * int(i), int(a[i])) for i in np.flatnonzero(hit)]
        del a
        return out


def main(d):
    files = [p for p in sorted(glob.glob(d + "/dyld_shared_cache_arm64e*")) if not p.endswith((".map", ".atlas", ".symbols")) and ":" not in p]
    jobs, images = [], []
    for p in files:
        with open(p, "rb") as f:
            h = f.read(0x200)
            if h[:7] != b"dyld_v1":
                continue
            o, n = struct.unpack_from("<II", h, 16)
            f.seek(o)
            for _ in range(n):
                a, s, fo, _, prot = struct.unpack("<QQQII", f.read(32))
                if prot & 4:
                    jobs += [(p, fo + i, min(1 << 26, s - i), a + i) for i in range(0, s, 1 << 26)]
            if p == files[0]:
                o, n = struct.unpack_from("<QQ", h, 0x88)       # imagesText: uuid, address, size, path
                f.seek(o)
                t = f.read(32 * n)
                for i in range(n):
                    a, s, po = struct.unpack_from("<QII", t, 32 * i + 16)
                    f.seek(po)
                    images.append((a, a + s, f.read(200).split(b"\0")[0].decode().split("/")[-1]))
    images.sort()
    starts = np.array([i[0] for i in images], dtype=np.uint64)
    where, words = collections.defaultdict(collections.Counter), collections.defaultdict(collections.Counter)
    with concurrent.futures.ProcessPoolExecutor(8) as pool:
        for r in pool.map(work, jobs):
            for k, a, w in r:
                i = int(np.searchsorted(starts, a, "right")) - 1
                where[k][images[i][2] if i >= 0 and a < images[i][1] else "?"] += 1
                words[k][w] += 1
    print(f"{sum(j[2] for j in jobs) >> 20} MB of code, {len(images)} images")
    for k in sorted(where, key=lambda k: -sum(where[k].values())):
        print(f"{'' if P[k][0].startswith(NOT_EMULATED) else 'emulated '}{sum(where[k].values()):7} {P[k][0]:32} {len(where[k]):4} images: " + ", ".join(f"{n} {c}" for n, c in where[k].most_common(5)))


main([a for a in sys.argv[1:] if a != "--all"][0])
