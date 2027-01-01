#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Set SF_RESTRICTED (SIP-protected) on files of an HFS+ image, as Apple's installer does on XNU.

libdmg-hfsplus cannot set BSD flags, so this edits the catalog.
Usage: hfs_restrict.py IMAGE PREFIX      files whose names start with PREFIX
       hfs_restrict.py IMAGE --system    files and folders that XNU protects: /System, /usr, /bin, /sbin, Safari, /Library/Apple

Who asks for the flag: XNU, to map a dyld shared cache (vm_unix.c shared_region_map_and_slide_setup);
rootless-init, which else "repairs" the whole volume at every boot; launchd, which else does not take the
services in /System/Library/LaunchDaemons for the system's own and refuses them their event streams.
Our kernel too: entitlements count only in such files (xnu/patches/0009).
"""
import mmap, struct, sys

SF_RESTRICTED_ADMIN = 0x08                # SF_RESTRICTED 0x00080000: bits 16-23 are adminFlags
ROOT = 2                                  # kHFSRootFolderID
PROTECTED = ("/System", "/usr", "/bin", "/sbin", "/Applications/Safari.app", "/Library/Apple")
# "*" (not protected), mount points and the Data template, from /System/Library/Sandbox/rootless.conf
NOT = {"/System/Library/Caches", "/System/Library/Extensions", "/System/Library/Speech", "/System/Library/Templates/Data",
       "/System/Library/User Template", "/System/Volumes", "/usr/libexec/cups", "/usr/local", "/usr/share/man",
       "/usr/share/snmp"}


def records(m):
    """(offset of the data, parent folder's ID, name) of each file and folder record of the catalog."""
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
    per = ns // bs
    for n in range(size // ns):
        part = blocks[n * per:(n + 1) * per]
        base = part[0] * bs
        if part[-1] - part[0] != per - 1:
            sys.exit("fragmented catalog node: not supported")
        if struct.unpack_from(">b", m, base + 8)[0] != -1:      # leaf nodes only
            continue
        for r in range(struct.unpack_from(">H", m, base + 10)[0]):
            k = base + struct.unpack_from(">H", m, base + ns - 2 * (r + 1))[0]
            klen, parent, nlen = struct.unpack_from(">HIH", m, k)
            d = k + 2 + klen
            if struct.unpack_from(">h", m, d)[0] in (1, 2):      # folder, file
                yield d, parent, m[k + 8:k + 8 + 2 * nlen].decode("utf-16-be", "replace")


def main(path, what):
    with open(path, "r+b") as f:
        m = mmap.mmap(f.fileno(), f.seek(0, 2))      # seek: block devices report st_size 0
        recs = list(records(m))
        kind = lambda d: struct.unpack_from(">h", m, d)[0]
        if what != "--system":
            chosen = [(d, name) for d, _, name in recs if kind(d) == 2 and name.startswith(what)]
        else:
            folders = {struct.unpack_from(">I", m, d + 8)[0]: (p, n) for d, p, n in recs if kind(d) == 1}
            paths = {ROOT: ""}

            def full(i):
                todo = []
                while i not in paths:
                    if i not in folders:
                        return None                  # HFS+'s own metadata folders
                    todo.append(i)
                    i = folders[i][0]
                for j in reversed(todo):
                    paths[j] = paths[folders[j][0]] + "/" + folders[j][1]
                return paths[todo[0] if todo else i]

            within = {}

            def protected(p):
                if p not in within:
                    within[p] = p not in NOT and (p in PROTECTED or ("/" in p[1:] and protected(p.rsplit("/", 1)[0])))
                return within[p]

            chosen, links = [], set()
            for d, parent, name in recs:
                up = full(parent)
                if up is not None and protected(up + "/" + name):
                    chosen.append((d, name))
                    if m[d + 48:d + 52] == b"hlnk":        # a hard link: its file is /private-data/iNode<n>
                        links.add("iNode%d" % struct.unpack_from(">I", m, d + 44)[0])
            chosen += [(d, n) for d, _, n in recs if n in links]
        for d, name in chosen:
            fmt = struct.unpack_from(">H", m, d + 42)[0] & 0o170000
            if fmt not in ((0o040000,) if kind(d) == 1 else (0o100000, 0o120000)):
                sys.exit(f"{name}: unexpected mode {fmt:o}; layout mismatch")
            m[d + 40] |= SF_RESTRICTED_ADMIN
        m.flush()
        print(f"SF_RESTRICTED set on {len(chosen)} files")
        if not chosen:
            sys.exit(1)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2])
