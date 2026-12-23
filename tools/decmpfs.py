#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
# M12 phase 2: decode APFS transparent compression (decmpfs) for files that 7-Zip extracted
# as NAME (empty), NAME:com.apple.decmpfs (the header) and NAME:com.apple.ResourceFork (the data).
# Supported: type 14 (LZBITMAP, data in the resource fork: a table of little-endian uint32
# offsets, then one chunk per 64 KiB of output); a chunk one byte longer than its output is stored raw.
#   python3 -I tools/decmpfs.py [-n] FILE...     (rewrites each FILE with its contents; -n: only compare with it)
# The format is as documented by eafer/libzbitmap (MIT, (c) 2022 Corellium LLC), which M12 phase 2 used;
# this is our own decoder, without that library, and much slower: meant for single files.
import struct
import sys


def u24(b, at):
    return b[at] | b[at + 1] << 8 | b[at + 2] << 16


def lzbitmap(src):
    """Magic 'ZBM\\t', then blocks { u24 length, u24 output length, u24 offsets of 3 tables }; output length 0 ends."""
    if src[:4] != b"ZBM\t":
        raise ValueError("no LZBITMAP data")
    out, at = bytearray(), 4
    while at + 6 <= len(src):
        length, want = u24(src, at), u24(src, at + 3)
        if want == 0:
            break
        b = src[at:at + length]
        if length < 6 or len(b) != length:
            raise ValueError("bad block length")
        at += length
        if length == want + 6:                          # stored
            out += b[6:]
            continue
        periods, bitmaps, codes = u24(b, 6), u24(b, 9), 2 * u24(b, 12)      # codes: a table of half bytes
        bits = int.from_bytes(b[-17:], "little")        # 12 frequent (bitmap, size of the new period) pairs
        table = [(bits >> 10 * i & 0xFF, bits >> 10 * i + 8 & 3) for i in range(12)]
        data, period, end = 15, 8, len(out) + want

        def code():
            nonlocal codes
            v = b[codes >> 1] >> 4 * (codes & 1) & 15
            codes += 1
            return v

        while len(out) < end:
            c, repeat = code(), 1
            if c == 15:
                raise ValueError("bad code")
            if end - len(out) > 8:
                n = code()
                if n == 15:
                    repeat = 4
                    while n == 15:
                        n = code()
                        repeat += n
                else:
                    codes -= 1
            for _ in range(repeat):
                if c > 2:
                    bitmap, size = table[c - 3]
                else:
                    bitmap, size = b[bitmaps], c
                    bitmaps += 1
                if size:
                    period = int.from_bytes(b[periods:periods + size], "little")
                    periods += size
                if not 0 < period:
                    raise ValueError("bad period")
                for i in range(min(8, end - len(out))):
                    if bitmap >> i & 1:
                        out.append(b[data])
                        data += 1
                    else:
                        if period > len(out):
                            raise ValueError("bad period")
                        out.append(out[-period])
    return bytes(out)


def main():
    names = sys.argv[1:]
    compare = names[:1] == ["-n"]
    total = 0
    for name in names[compare:]:
        magic, typ, size = struct.unpack_from("<4sIQ", open(name + ":com.apple.decmpfs", "rb").read())
        if magic != b"fpmc" or typ != 14:
            raise SystemExit(f"{name}: decmpfs {magic} type {typ} not supported")
        rsrc = open(name + ":com.apple.ResourceFork", "rb").read()
        n = (size + 0xFFFF) // 0x10000
        offs = struct.unpack_from(f"<{n + 1}I", rsrc)
        if offs[0] != 4 * (n + 1):
            raise SystemExit(f"{name}: unexpected chunk table ({offs[0]} for {n} chunks)")
        out = bytearray()
        for i in range(n):
            chunk, want = rsrc[offs[i]:offs[i + 1]], min(0x10000, size - i * 0x10000)
            part = chunk[1:] if len(chunk) == want + 1 and chunk[0] == 0xFF else lzbitmap(chunk)
            if len(part) != want:
                raise SystemExit(f"{name}: chunk {i}: {len(part)} of {want} bytes")
            out += part
        if compare:
            same = out == open(name, "rb").read()
            print(f"{name}: {'same' if same else 'DIFFERENT'}, {size} bytes")
            if not same:
                raise SystemExit(1)
        else:
            open(name, "wb").write(out)
        total += size
    print(f"decmpfs: {len(names) - compare} files, {total} bytes")


if __name__ == "__main__":
    main()
