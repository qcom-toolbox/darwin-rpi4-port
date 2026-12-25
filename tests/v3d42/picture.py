#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""picture.py SCENE OUTPUT-OF-GPURUN PICTURE.png: compares a picture of tests/v3d42 with what it has to be, worked out
here pixel by pixel, and writes it as a PNG (with the difference beside it)."""
import re, struct, sys, zlib
W = H = 128
scene, name, png = sys.argv[1:]
words = []
for line in open(name):
    m = re.match(r"\s*(?:[A-Z]\+)?(?:0x)?[0-9a-f]+: (.*)", line)
    if m and "gpurun" not in line:
        words += [int(v, 16) for v in m.group(1).split()]
if len(words) != W * H:
    sys.exit("%d words, not %d" % (len(words), W * H))
got = [((v >> 16) & 255, (v >> 8) & 255, v & 255, v >> 24) for v in words]

def corners(*v):                                             # clip space to pixels, y downwards
    return [((x + 1) * W / 2, (1 - y) * H / 2, z, c) for x, y, z, c in v]
R, G, B = (1, 0, 0), (0, 1, 0), (0, 0, 1)
shapes = {
    "triangle": [corners((-.75, -.75, .5, R), (.75, -.75, .5, G), (0, .75, .5, B))],
    "depth": [corners((-.75, -.75, .1, R), (.75, 0, .9, R), (-.75, .75, .1, R)),
              corners((.75, -.75, .1, G), (.75, .75, .1, G), (-.75, 0, .9, G))],
    "texture": [],
}[scene]
want, edge = [], []
for y in range(H):
    for x in range(W):
        px, py, c, near, close = x + .5, y + .5, (51, 102, 153), 1.0, False
        if scene == "texture":
            u, v = x * 32 // W, y * 32 // H
            c = ((u ^ v) << 3, v << 3, u << 3)
        depths = []
        for (ax, ay, az, ac), (bx, by, bz, bc), (dx, dy, dz, dc) in shapes:
            area = (bx - ax) * (dy - ay) - (dx - ax) * (by - ay)
            w0 = ((bx - px) * (dy - py) - (dx - px) * (by - py)) / area
            w1 = ((dx - px) * (ay - py) - (ax - px) * (dy - py)) / area
            w2 = 1 - w0 - w1
            if min(w0, w1, w2) > -.02: close |= min(w0, w1, w2) < .02
            if min(w0, w1, w2) < 0: continue
            z = w0 * az + w1 * bz + w2 * dz
            depths.append(z)
            if z < near:
                near, c = z, tuple(255 * (w0 * p + w1 * q + w2 * r) for p, q, r in zip(ac, bc, dc))
        if len(depths) == 2 and abs(depths[0] - depths[1]) < .02: close = True
        want.append(c); edge.append(close)
wrong = [i for i in range(W * H) if max(abs(got[i][k] - want[i][k]) for k in range(3)) > 1.5 or got[i][3] != 255]
inside = [i for i in wrong if not edge[i]]
print("%s: %d pixels, %d differ, %d of them away from edges" % (scene, W * H, len(wrong), len(inside)))
for i in inside[:5]:
    print("  (%d, %d): %s, not %s" % (i % W, i // W, got[i], tuple(round(v) for v in want[i])))
bad, deep = set(wrong), set(inside)
rows = bytearray()
for y in range(H * 3):
    rows += b"\0"
    for x in range(W * 3):
        rows += bytes(got[y // 3 * W + x // 3][:3])
    for x in range(W * 3):
        i = y // 3 * W + x // 3
        rows += bytes(3) if i not in bad else (b"\xff\0\0" if i in deep else b"\x60\x60\x60")
def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
open(png, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W * 6, H * 3, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(bytes(rows))) + chunk(b"IEND", b""))
sys.exit(bool(inside))
