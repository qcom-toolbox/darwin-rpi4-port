#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Replay the journal of the HFS+ volume in partition 1 of a card image, and make the volume larger, in place.

Usage: hfs_grow.py IMAGE          only replay the journal
       hfs_grow.py IMAGE MIB      also grow the partition and the volume to MIB

IMAGE: MBR, partition 1 (the only one) at 1 MiB. Replay before changing an image by other means (hfsplus addall,
hfs_restrict.py): the next boot replays what is left in the journal, over those changes. Linux's fsck.hfsplus
does not replay it. The allocation bitmap gets a second extent at the start
of the new space; the alternate volume header moves to the new end. Check the result with fsck.hfsplus -fn.
Layout: Apple Technical Note TN1150; journal: Apple's hfs, core/hfs_journal.h.
"""
import mmap
import os
import struct
import subprocess
import sys

PART = 1 << 20


def checksum(data):
    c = 0
    for b in data:
        c = (c << 8 ^ c + b) & 0xFFFFFFFF
    return ~c & 0xFFFFFFFF


def replay(m, vh):
    if not struct.unpack_from(">I", m, vh + 4)[0] & 0x2000:                 # not journaled
        return
    bs, = struct.unpack_from(">I", m, vh + 40)
    ib, = struct.unpack_from(">I", m, vh + 12)
    j = PART + struct.unpack_from(">Q", m, PART + ib * bs + 36)[0]
    e = "<" if m[j:j + 4] == b"xLNJ" else ">"
    magic, endian, start, stop, size, lsize, _, hsize = struct.unpack_from(e + "IIQQQIII", m, j)
    if magic != 0x4A4E4C78 or endian != 0x12345678:
        sys.exit("bad journal header")
    pos = start

    def take(n):                                                            # the ring starts after the header
        nonlocal pos
        out = b""
        while n:
            k = min(n, size - pos)
            out += m[j + pos:j + pos + k]
            pos, n = pos + k, n - k
            if pos == size:
                pos = hsize
        return out

    lists = blocks = 0
    while pos != stop:
        h = take(lsize)
        _, count, used, want, flags = struct.unpack_from(e + "HHIII", h)
        if checksum(h[:8] + bytes(4) + h[12:32]) != want or not 1 <= count <= (lsize - 16) // 16:
            sys.exit(f"bad transaction at {pos:#x}: nothing of it was written")
        for i in range(1, count):
            num, length, _ = struct.unpack_from(e + "QII", h, 16 + 16 * i)
            data = take(length)
            if num != 0xFFFFFFFFFFFFFFFF:
                m[PART + num * hsize:PART + num * hsize + length] = data
                blocks += 1
        lists += 1
    struct.pack_into(e + "Q", m, j + 8, stop)                               # start = end: empty
    head = bytes(m[j:j + 36]) + bytes(4) + bytes(m[j + 40:j + 44])
    struct.pack_into(e + "I", m, j + 36, checksum(head))
    print(f"journal: {lists} block lists, {blocks} blocks replayed")


def main():
    image, mib = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 0
    if not mib:
        with open(image, "r+b") as f:
            m = mmap.mmap(f.fileno(), 0)
            replay(m, PART + 1024)
            m.flush()
        return
    need = PART + (mib << 20)
    size = max(os.path.getsize(image), 1 << (need - 1).bit_length())        # QEMU wants a power of two for a card
    with open(image, "r+b") as f:
        f.truncate(size)
        m = mmap.mmap(f.fileno(), need)
        vh = PART + 1024
        if m[vh:vh + 2] not in (b"H+", b"HX"):
            sys.exit("no HFS+ volume in partition 1")
        replay(m, vh)
        bs, total, free = struct.unpack_from(">III", m, vh + 40)
        new = (mib << 20) // bs
        if new <= total:
            sys.exit(f"the volume already has {total} blocks of {bs} bytes")
        a = vh + 112                                                        # allocationFile: size, clump, blocks, 8 extents
        asize, clump, ablocks = struct.unpack_from(">QII", m, a)
        ext = [list(struct.unpack_from(">II", m, a + 16 + 8 * i)) for i in range(8)]
        used = [e for e in ext if e[1]]
        if sum(e[1] for e in used) != ablocks or len(used) == 8:
            sys.exit("allocation file has too many extents: not supported")
        extra = max(0, -(-new // (8 * bs)) - ablocks)
        first = total                                                       # the new space starts here
        if extra:
            used.append([first, extra])
        where = [s + i for s, c in used for i in range(c)]

        def mark(block, on):
            p = PART + where[block // (8 * bs)] * bs + (block >> 3) % bs
            bit = 0x80 >> (block & 7)
            was = bool(m[p] & bit)
            m[p] = m[p] | bit if on else m[p] & ~bit
            return was

        # Bits past the old end were padding: clear them, and the new bitmap blocks, before use.
        for b in range(first, min(new, ablocks * 8 * bs)):
            mark(b, False)
        for i in range(extra):
            p = PART + (first + i) * bs
            m[p:p + bs] = bytes(bs)
        # The alternate header lies 1024 bytes before the end, the last 512 bytes are reserved.
        def tail(n):
            return range((n * bs - 1024) // bs, n)
        for b in tail(total):
            if mark(b, False):
                free += 1
        free += new - total
        for b in [first + i for i in range(extra)] + list(tail(new)):
            if not mark(b, True):
                free -= 1
        struct.pack_into(">II", m, vh + 44, new, free)
        struct.pack_into(">QII", m, a, len(where) * bs, clump, len(where))
        for i in range(8):
            struct.pack_into(">II", m, a + 16 + 8 * i, *(used[i] if i < len(used) else (0, 0)))
        old = PART + total * bs - 1024
        m[old:old + 512] = bytes(512)
        alt = PART + new * bs - 1024
        m[alt:alt + 512] = m[vh:vh + 512]
        m.flush()
    subprocess.run(["sfdisk", "-q", image], input=f"label: dos\nstart=2048, size={mib * 2048}, type=af\n", text=True, check=True)
    print(f"{image}: {total} -> {new} blocks of {bs} bytes, {free * bs / 1e9:.1f} GB free")


if __name__ == "__main__":
    main()
