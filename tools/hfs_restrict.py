#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Set SF_RESTRICTED (SIP-protected) on files of an HFS+ image whose names start with a prefix.

XNU maps a dyld shared cache only if its files carry this flag, as they do on XNU (vm_unix.c
shared_region_map_and_slide_setup). libdmg-hfsplus cannot set BSD flags, so this edits the catalog.
Usage: hfs_restrict.py IMAGE PREFIX
"""
import mmap, struct, sys

SF_RESTRICTED_ADMIN = 0x08                # SF_RESTRICTED 0x00080000: bits 16-23 are adminFlags


def main(path, prefix):
    with open(path, "r+b") as f:
        m = mmap.mmap(f.fileno(), f.seek(0, 2))      # seek: block devices report st_size 0
        vh = 1024
        if m[vh:vh + 2] not in (b"H+", b"HX"):
            sys.exit("not an HFS+ volume")
        bs = struct.unpack_from(">I", m, vh + 40)[0]
        # catalogFile fork: logicalSize, clumpSize, totalBlocks, 8 extents
        size, _, total = struct.unpack_from(">QII", m, vh + 272)
        ext = [struct.unpack_from(">II", m, vh + 272 + 16 + 8 * i) for i in range(8)]
        if sum(c for _, c in ext) != total:
            sys.exit("catalog has overflow extents: not supported")
        blocks = [s + i for s, c in ext for i in range(c)]
        ns = struct.unpack_from(">H", m, blocks[0] * bs + 14 + 18)[0]
        if ns % bs:
            sys.exit("node size is not a multiple of the block size")
        per, done = ns // bs, 0
        for n in range(size // ns):
            part = blocks[n * per:(n + 1) * per]
            base = part[0] * bs
            if part[-1] - part[0] != per - 1:
                sys.exit("fragmented catalog node: not supported")
            if struct.unpack_from(">b", m, base + 8)[0] != -1:      # leaf nodes only
                continue
            for r in range(struct.unpack_from(">H", m, base + 10)[0]):
                k = base + struct.unpack_from(">H", m, base + ns - 2 * (r + 1))[0]
                klen, _, nlen = struct.unpack_from(">HIH", m, k)
                name = m[k + 8:k + 8 + 2 * nlen].decode("utf-16-be", "replace")
                d = k + 2 + klen
                if struct.unpack_from(">h", m, d)[0] != 2 or not name.startswith(prefix):
                    continue                                        # 2 = file record
                if struct.unpack_from(">H", m, d + 42)[0] & 0o170000 != 0o100000:
                    sys.exit(f"{name}: unexpected mode; layout mismatch")
                m[d + 40] |= SF_RESTRICTED_ADMIN
                done += 1
        m.flush()
        print(f"SF_RESTRICTED set on {done} files")
        if not done:
            sys.exit(1)


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
