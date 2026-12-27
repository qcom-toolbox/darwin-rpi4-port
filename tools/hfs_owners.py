#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Give files and folders of an HFS+ image the owners of a list: hfs_owners.py IMAGE OWNERS

OWNERS is what "mac_owners.py list" prints, lines "uid:gid /path". libdmg-hfsplus makes everything root's, and XNU's
services cannot then write in their own folders. The root folder "/", which mkfs.hfsplus leaves without an owner (99, XNU
then shows whoever looks as its owner), becomes root's. It has no mode either, and without one XNU ignores the stored owner
(getbsdattr in hfs_catalog.c), so it gets 0755. Edits the catalog, like hfs_restrict.py; the image must not be mounted.
"""
import mmap, struct, sys

from hfs_restrict import ROOT, records


def main(image, owners):
    want = {"/": (0, 0)}
    for line in open(owners, encoding="utf-8"):
        ids, _, path = line.rstrip("\n").partition(" ")
        want[path] = tuple(map(int, ids.split(":")))
    with open(image, "r+b") as f:
        m = mmap.mmap(f.fileno(), f.seek(0, 2))      # seek: block devices report st_size 0
        entries = {(parent, name): d for d, parent, name in records(m)}
        done, missing = 0, []
        for path, ids in want.items():
            folder, d = ROOT, None
            if path == "/":
                folder, path = 1, next(name for parent, name in entries if parent == 1)
            for name in path.strip("/").split("/"):
                d = entries.get((folder, name))
                if d is None:
                    break
                folder = struct.unpack_from(">I", m, d + 8)[0] if struct.unpack_from(">h", m, d)[0] == 1 else None
            if d is None:
                missing.append(path)
            elif m[d + 48:d + 52] == b"hlnk" and folder is None:
                sys.exit(f"{path}: a hard link, not supported")
            else:
                if not struct.unpack_from(">H", m, d + 42)[0] & 0o170000:
                    if struct.unpack_from(">h", m, d)[0] != 1:
                        sys.exit(f"{path}: a file without a mode")
                    struct.pack_into(">H", m, d + 42, 0o40755)
                struct.pack_into(">II", m, d + 32, *ids)
                done += 1
        m.flush()
    print(f"owners: {done} set, {len(missing)} not in the image")
    for path in missing:
        print("  not there:", path)
    return done == 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]) if len(sys.argv) == 3 else __doc__)
