#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Checksums of all files of an HFS+ volume, read without mounting it: hfs_sums.py IMAGE OFFSET > LIST

OFFSET: where the volume starts in IMAGE, in bytes. Each line: file ID, size and SHA-1 of the data fork, size and SHA-1
of the resource fork (compressed files keep their contents there), path. Finds the blocks through the catalog and the
extents overflow file, so two lists of one volume, before and after its blocks were moved, must be equal.
Also stops if a file has blocks outside the volume or if two files share one.
"""
import hashlib, mmap, struct, sys


def main(image, offset):
    f = open(image, "rb")
    vh = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ, offset=offset)
    if vh[1024:1026] not in (b"H+", b"HX"):
        sys.exit("not an HFS+ volume")
    bs, total = struct.unpack_from(">II", vh, 1024 + 40)
    used = bytearray(total)

    def fork(p, at):
        size, _, blocks = struct.unpack_from(">QII", p, at)
        return size, blocks, [e for e in struct.iter_unpack(">II", p[at + 16:at + 80]) if e[1]]

    def take(extents, who):
        for s, n in extents:
            if s + n > total:
                sys.exit(f"{who}: blocks {s}+{n} outside the volume of {total}")
            if used.count(1, s, s + n):
                sys.exit(f"{who}: blocks {s}+{n} belong to another file, too")
            used[s:s + n] = b"\1" * n

    def data(extents, size):
        for s, n in extents:
            for at in range(s * bs, min((s + n) * bs, s * bs + size), 1 << 22):
                k = min(1 << 22, (s + n) * bs - at, size)
                yield vh[at:at + k]
                size -= k

    def leaves(tree):
        ns = struct.unpack_from(">H", tree, 14 + 18)[0]
        for n in range(0, len(tree), ns):
            if tree[n + 8] != 0xff:
                continue
            for r in range(struct.unpack_from(">H", tree, n + 10)[0]):
                k = n + struct.unpack_from(">H", tree, n + ns - 2 * (r + 1))[0]
                yield k, k + 2 + struct.unpack_from(">H", tree, k)[0]

    more = {}                                    # (file, fork) -> [(first block in the file, extents)]
    size, blocks, ext = fork(vh, 1024 + 192)     # extents overflow file: its own extents are all in the header
    take(ext, "extents file")
    over = b"".join(data(ext, size))
    for k, d in leaves(over):
        kind, file, start = struct.unpack_from(">BxII", over, k + 2)
        more.setdefault((file, kind), []).append((start, [e for e in struct.iter_unpack(">II", over[d:d + 64]) if e[1]]))

    def whole(file, kind, p, at, who):
        size, blocks, ext = fork(p, at)
        for _, e in sorted(more.pop((file, kind), [])):
            ext = ext + e
        if sum(n for _, n in ext) != blocks:
            sys.exit(f"{who}: {blocks} blocks expected, {sum(n for _, n in ext)} found")
        take(ext, who)
        return size, ext

    for at, file, name in ((112, 6, "allocation file"), (352, 8, "attributes file"), (432, 7, "startup file")):
        whole(file, 0, vh, 1024 + at, name)
    size, ext = whole(4, 0, vh, 1024 + 272, "catalog")
    cat = b"".join(data(ext, size))
    folders, files = {}, []
    for k, d in leaves(cat):
        kind = struct.unpack_from(">h", cat, d)[0]
        if kind not in (1, 2):
            continue
        parent, n = struct.unpack_from(">IH", cat, k + 2)
        name, ident = cat[k + 8:k + 8 + 2 * n].decode("utf-16-be", "replace"), struct.unpack_from(">I", cat, d + 8)[0]
        if kind == 1:
            folders[ident] = (parent, name)
        else:
            files.append((ident, parent, name, d))

    def path(parent, name):
        while parent in folders and parent != 2:
            parent, up = folders[parent]
            name = up + "/" + name
        return name

    for ident, parent, name, d in sorted(files):
        line = [str(ident)]
        for kind, at in ((0, 88), (0xff, 168)):
            size, ext = whole(ident, kind, cat, d + at, name)
            h = hashlib.sha1()
            for part in data(ext, size):
                h.update(part)
            line += [str(size), h.hexdigest() if size else "-"]
        print(*line, path(parent, name).replace("\0", "\\0").replace("\n", "\\n"))
    if more:
        sys.exit(f"extents of files that do not exist: {sorted(more)[:5]}")
    print(f"{len(files)} files, {sum(used)} of {total} blocks", file=sys.stderr)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], int(sys.argv[2]))
