#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Look into the owner's own dyld shared cache: find functions and disassemble them.

  dsc_dis.py CACHE_DIR images PATTERN          images whose path matches
  dsc_dis.py CACHE_DIR syms IMAGE PATTERN      symbols of one image (exports and locals it keeps)
  dsc_dis.py CACHE_DIR dis IMAGE SYMBOL [N]    disassemble N instructions (default: to the next symbol)
  dsc_dis.py CACHE_DIR calls IMAGE PATTERN     direct calls (bl/b) in one image to functions that match
  dsc_dis.py CACHE_DIR addr ADDRESS [N]        image, nearest symbol and code around an unslid address
Needs python3-capstone. Output is for study only; do not commit it.
"""
import bisect, glob, mmap, re, struct, sys


class Cache:
    def __init__(self, d):
        self.maps = []
        for p in sorted(glob.glob(d + "/dyld_shared_cache_arm64e*")):
            if p.endswith((".map", ".atlas")) or ":" in p:
                continue
            f = open(p, "rb")
            m = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
            if m[:7] != b"dyld_v1":
                continue
            off, n = struct.unpack_from("<II", m, 16)
            for i in range(n):
                a, s, o = struct.unpack_from("<QQQ", m, off + 32 * i)
                self.maps.append((a, s, o, m))
            if p.endswith("arm64e"):
                self.main = m
        self.maps.sort(key=lambda t: t[0])
        self.starts = [t[0] for t in self.maps]
        ioff, icnt = struct.unpack_from("<II", self.main, 0x1C0)
        self.images = []
        for i in range(icnt):
            a, _, _, po, _ = struct.unpack_from("<QQQII", self.main, ioff + 32 * i)
            self.images.append((a, self.main[po:self.main.find(b"\0", po)].decode()))

    def at(self, a):
        i = bisect.bisect_right(self.starts, a) - 1
        s, n, o, m = self.maps[i]
        if i < 0 or a >= s + n:
            raise SystemExit(f"address {a:#x} is in no mapping")
        return m, o + a - s

    def read(self, a, n):
        m, o = self.at(a)
        return m[o:o + n]

    def cstr(self, a):
        m, o = self.at(a)
        return m[o:m.find(b"\0", o)].decode("utf-8", "replace")

    def image(self, pat):
        c = [i for i in self.images if i[1].endswith("/" + pat)] or [i for i in self.images if re.search(pat, i[1])]
        if not c:
            raise SystemExit(f"no image matches {pat}")
        return c[0]

    def segs_syms(self, base):
        ncmds = struct.unpack("<I", self.read(base + 16, 4))[0]
        p, segs, st = base + 32, [], None
        for _ in range(ncmds):
            c, s = struct.unpack("<II", self.read(p, 8))
            if c == 0x19:
                nm, va, vs, fo = struct.unpack("<16sQQQ", self.read(p + 8, 40))
                segs.append((nm.rstrip(b"\0").decode(), va, vs, fo))
            elif c == 2:
                st = struct.unpack("<IIII", self.read(p + 8, 16))
            p += s
        le = next(s for s in segs if s[0] == "__LINKEDIT")
        syms = []
        if st:
            for i in range(st[1]):
                x, t, sect, _, v = struct.unpack("<IBBHQ", self.read(le[1] + st[0] - le[3] + 16 * i, 16))
                if (t & 0x0E) == 0x0E and v and not t & 0xE0:
                    n = self.cstr(le[1] + st[2] - le[3] + x)
                    if n and n != "<redacted>":
                        syms.append((v, n))
        return segs, sorted(set(syms))


def dis(c, a, n, syms):
    import capstone
    cs = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_ARM)
    by = dict(syms)
    pages = {}
    for off in range(0, 4 * n, 4):
        pc, raw = a + off, c.read(a + off, 4)
        i = next(cs.disasm(raw, pc), None)
        t = f"{i.mnemonic} {i.op_str}" if i else ".inst 0x%08x" % struct.unpack("<I", raw)[0]
        note = ""
        if i and i.mnemonic == "adrp":
            r, v = i.op_str.split(", ")
            pages[r] = int(v.lstrip("#"), 16)
        m = re.match(r"(?:add) (\w+), (\w+), #(\w+)$", t)
        if m and m[2] in pages:
            v = pages[m[2]] + int(m[3], 0)
            note = f"  ; {v:#x}"
            try:
                s = c.cstr(v)
                if s and s.isprintable() and len(s) < 120:
                    note += f' "{s}"'
            except SystemExit:
                pass
        m = re.match(r"(?:bl|b|b\.\w+|cbn?z|tbn?z) (?:.*, )?#(0x\w+)$", t)
        if m and int(m[1], 16) in by:
            note = "  ; " + by[int(m[1], 16)]
        elif m and t.startswith(("bl ", "b ")):
            note = "  ; " + stub(c, int(m[1], 16))
        print(f"  {pc:#x}: {t}{note}")


SYMS = {}


def symbol_at(c, a):
    i = max((x for x in c.images if x[0] <= a), default=None)
    if not i:
        return "?"
    if i[0] not in SYMS:
        try:
            SYMS[i[0]] = c.segs_syms(i[0])[1]
        except (SystemExit, StopIteration):
            SYMS[i[0]] = []
    s = SYMS[i[0]]
    k = bisect.bisect_right(s, (a, "\xff")) - 1
    return f"{s[k][1]}+{a - s[k][0]:#x} ({i[1].rsplit('/', 1)[-1]})" if k >= 0 else i[1]


def stub(c, a):
    """Name of the function at a, or, for stubs (adrp/add/br, adrp/ldr/br, also chained), of the target."""
    first = a
    for _ in range(4):
        try:
            w = struct.unpack("<IIII", c.read(a, 16))
        except (SystemExit, struct.error):
            break
        if w[0] & 0x9F000000 != 0x90000000:
            break
        imm = ((w[0] >> 5 & 0x7FFFF) << 2 | w[0] >> 29 & 3)
        imm -= (imm & 0x100000) << 1
        page = (a & ~0xFFF) + (imm << 12)
        if w[1] & 0xFF800000 == 0x91000000:
            t = page + (w[1] >> 10 & 0xFFF)
            # arm64e stub: x17 = address of the pointer, ldr x16, [x17], braa
            if w[2] & 0xFFC00000 == 0xF9400000 and w[2] >> 5 & 31 == w[1] & 31:
                t = pointer(c, t + (w[2] >> 10 & 0xFFF) * 8)
        elif w[1] & 0xFFC00000 == 0xF9400000:
            t = pointer(c, page + (w[1] >> 10 & 0xFFF) * 8)
        else:
            break
        a = t
    return symbol_at(c, a) + (" [stub]" if a != first else "")


def pointer(c, a):
    """A pointer in the cache's data: its low 34 bits are the offset from the cache's base (slide info v5)."""
    v = struct.unpack("<Q", c.read(a, 8))[0]
    return 0x180000000 + (v & 0x3FFFFFFFF)


def main(v):
    if len(v) < 4:
        raise SystemExit(__doc__)
    c = Cache(v[1])
    if v[2] == "images":
        for a, p in c.images:
            if re.search(v[3], p):
                print(f"{a:#x} {p}")
    elif v[2] == "syms":
        for a, n in c.segs_syms(c.image(v[3])[0])[1]:
            if re.search(v[4], n):
                print(f"{a:#x} {n}")
    elif v[2] == "dis":
        syms = c.segs_syms(c.image(v[3])[0])[1]
        k = next((k for k, s in enumerate(syms) if s[1] in (v[4], "_" + v[4])), None)
        if k is None:
            raise SystemExit("no such symbol")
        nxt = next((s[0] for s in syms[k + 1:] if s[0] > syms[k][0]), syms[k][0] + 400)
        print(syms[k][1])
        dis(c, syms[k][0], int(v[5]) if len(v) > 5 else min(400, (nxt - syms[k][0]) // 4), syms)
    elif v[2] == "calls":
        t = next(s for s in c.segs_syms(c.image(v[3])[0])[0] if s[0] == "__TEXT")
        names = {}
        for i, (w,) in enumerate(struct.iter_unpack("<I", c.read(t[1], t[2] & ~3))):
            if w & 0x7C000000 == 0x14000000:
                pc = t[1] + 4 * i
                a = pc + (((w & 0x3FFFFFF) ^ 0x2000000) - 0x2000000) * 4
                if a not in names:
                    try:
                        names[a] = stub(c, a)
                    except (SystemExit, struct.error):
                        names[a] = "?"
                n = names[a]
                if "+0x0 " in n and re.search(v[4], n):
                    print(f"{pc:#x} in {symbol_at(c, pc)}: {n}")
    elif v[2] == "addr":
        a, n = int(v[3], 16), int(v[4]) if len(v) > 4 else 12
        print(symbol_at(c, a))
        dis(c, a - 4 * (n - 2), n, [])


if __name__ == "__main__":
    main(sys.argv)
