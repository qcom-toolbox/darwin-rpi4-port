#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""The patches in xnu/patches that bring files of our own, made from the sources in xnu/a72, xnu/graphics and xnu/sandbox.

  python3 -I tools/xnu_patches.py            writes the patches anew where a source has changed
  python3 -I tools/xnu_patches.py --check    only says which differ; exit 1 if any does
  python3 -I tools/xnu_patches.py --tree T   also puts the files into a source tree that is patched already (the folder that holds
                                             xnu/), and marks that tree (stamp-ours next to it) as patched

A new file in a patch is one block of lines that all begin with +. Everything else in the patches is left as it is.
"""
import argparse
import os
import pathlib
import re
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
NEW_FILE = re.compile(rb"(?m)^\+\+\+ b/(\S+)[^\n]*\n(@@ -0,0 \+1(?:,\d+)? @@[^\n]*\n((?:\+[^\n]*\n)+))")


def main():
    args = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    args.add_argument("--check", action="store_true")
    args.add_argument("--tree", type=pathlib.Path)
    args = args.parse_args()
    sources = {p.name: p for d in ("a72", "graphics", "sandbox") for p in (ROOT / "xnu" / d).iterdir() if p.is_file()}
    if args.tree and not (args.tree / "xnu").is_dir():
        sys.exit(f"{args.tree}: no folder xnu in it")
    changed = 0
    for patch in sorted((ROOT / "xnu/patches").glob("*.patch")):
        old = patch.read_bytes()

        def block(m):
            nonlocal changed
            path = m[1].decode()
            source = sources.get(path.rsplit("/", 1)[1])
            if source is None:
                return m[0]
            text = source.read_bytes().replace(b"\r\n", b"\n")
            if args.tree and not args.check and (args.tree / path).exists():        # else the patch itself brings it
                if (args.tree / path).read_bytes() != text:
                    (args.tree / path).write_bytes(text)
                    print(f"tree: {path}")
            lines = text.splitlines(keepends=True)
            new = b"@@ -0,0 +1,%d @@\n" % len(lines) + b"".join(b"+" + line for line in lines)
            if new == m[2] or m[3] == new.split(b"\n", 1)[1]:
                return m[0]
            changed += 1
            print(f"{patch.name}: {source.relative_to(ROOT).as_posix()} {'differs' if args.check else 'taken over'}")
            return m[0][: m.start(2) - m.start(0)] + new

        new = NEW_FILE.sub(block, old)
        if new != old and not args.check:
            patch.write_bytes(new)
    stamp = args.tree and args.tree.parent / "stamp-ours"
    if stamp and not args.check and stamp.exists():
        # Or the build would try the changed patches on the patched tree a second time. Newer than every patch, also when the clocks of
        # Windows and WSL differ.
        new = max([time.time()] + [p.stat().st_mtime for p in (ROOT / "xnu/patches").glob("*.patch")]) + 0.001
        os.utime(stamp, (new, new))
    print(f"{changed} files differ" if args.check else f"{changed} files taken over")
    return 1 if args.check and changed else 0


if __name__ == "__main__":
    sys.exit(main())
