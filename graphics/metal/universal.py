#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# M14, G8: a bundle for ordinary programs (arm64) and for Apple's own, such as WindowServer (arm64e), from an arm64 one.
#   universal.py ARM64-BUNDLE OUTPUT
# As ProjectMalum's malum-metal/packaging/slice.hpp does it (MIT, Copyright (c) 2026 cam396 and the pectin contributors):
# the same code, but the list of pointers that dyld fills in is written in arm64e's format, without signed pointers. That
# is enough on a processor without pointer authentication. Then "lipo" and the ad-hoc signature, which cover each part.
import hashlib, struct, sys

SEGMENT, SIGNATURE, FIXUPS = 0x19, 0x1d, 0x80000034
ARM64, ARM64E = (0x0100000c, 0), (0x0100000c, 0x80000002)
PTR_64, PTR_ARM64E_USERLAND24 = 2, 12


def commands(b):
    kind = struct.unpack_from("<IIII", b)
    assert kind in ((0xfeedfacf, *ARM64, 8), (0xfeedfacf, *ARM64E, 8)), "not an arm64 bundle"
    at = 32
    for _ in range(struct.unpack_from("<I", b, 16)[0]):
        kind, size = struct.unpack_from("<II", b, at)
        yield kind, at
        at += size


def convert(b):
    segments, fixups = [], None
    for kind, at in commands(b):
        if kind == SEGMENT:
            segments.append(struct.unpack_from("<4Q", b, at + 24))         # vmaddr, vmsize, fileoff, filesize
        elif kind == FIXUPS:
            fixups = struct.unpack_from("<I", b, at + 8)[0]
    assert segments[0][0] == 0 and fixups
    version, starts, _, _, imports = struct.unpack_from("<5I", b, fixups)
    assert version == 0
    starts += fixups
    count = struct.unpack_from("<I", b, starts)[0]
    assert count == len(segments)
    changed = 0
    for (vmaddr, _, fileoff, _), info in zip(segments, struct.unpack_from("<%dI" % count, b, starts + 4)):
        if not info:
            continue
        info += starts
        _, page, form, offset, _, pages = struct.unpack_from("<IHHQIH", b, info)
        assert form == PTR_64 and offset == vmaddr
        struct.pack_into("<H", b, info + 6, PTR_ARM64E_USERLAND24)
        for i, first in enumerate(struct.unpack_from("<%dH" % pages, b, info + 22)):
            if first == 0xffff:
                continue
            assert not first & 0x8000
            at = fileoff + i * page + first
            while True:
                word = struct.unpack_from("<Q", b, at)[0]
                step = word >> 51 & 0xfff                                  # in units of 4 bytes, arm64e: 8
                assert step % 2 == 0 and at % 8 == 0
                new = (step // 2) << 51 | (word >> 63) << 62
                if word >> 63:                                             # from another library: number, addend
                    assert word & 0xffffff < imports and not word >> 32 & 0x7ffff
                    new |= word & 0xffffff | (word >> 24 & 0xff) << 32
                else:                                                      # in this one: address, top byte
                    assert not word >> 44 & 0x7f
                    new |= word & 0xfffffffff | (word >> 36 & 0xff) << 43
                struct.pack_into("<Q", b, at, new)
                changed += 1
                if not step:
                    break
                at += step * 4
    struct.pack_into("<I", b, 8, ARM64E[1])
    return changed


# The linker's signature is a list of page hashes: written anew.
def sign(b):
    place = [struct.unpack_from("<I", b, at + 8)[0] for kind, at in commands(b) if kind == SIGNATURE][0]
    magic, _, blobs = struct.unpack_from(">3I", b, place)
    assert magic == 0xfade0cc0
    for i in range(blobs):
        d = place + struct.unpack_from(">I", b, place + 16 + i * 8)[0]
        if struct.unpack_from(">I", b, d)[0] != 0xfade0c02:
            continue
        hashes, _, _, pages, limit, size, kind, _, log = struct.unpack_from(">5I4B", b, d + 16)
        assert (size, kind) == (32, 2) and limit == place
        for n in range(pages):
            b[d + hashes + n * 32:d + hashes + n * 32 + 32] = \
                hashlib.sha256(b[n << log:min(n + 1 << log, limit)]).digest()


def check(b):
    old = bytes(b)
    sign(b)
    assert old == bytes(b), "the linker's signature is not what this script would write"


plain = bytearray(open(sys.argv[1], "rb").read())
check(plain)
other = bytearray(plain)
n = convert(other)
sign(other)
align, at, head, body = 14, 1 << 14, struct.pack(">2I", 0xcafebabe, 2), b""
for kind, part in ((ARM64, plain), (ARM64E, other)):
    head += struct.pack(">5I", *kind, at, len(part), align)
    body += bytes(part) + bytes(-len(part) % (1 << align))
    at += len(part) + -len(part) % (1 << align)
open(sys.argv[2], "wb").write(head + bytes((1 << align) - len(head)) + body)
print(f"universal: {n} pointers rewritten, {len(plain)} bytes for each kind")
