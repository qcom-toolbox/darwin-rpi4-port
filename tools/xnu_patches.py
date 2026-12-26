#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""The patches in xnu/patches that bring files of our own, made from the sources in xnu/a72, xnu/graphics and xnu/sandbox.

  python3 -I tools/xnu_patches.py            writes the patches anew where a source has changed
  python3 -I tools/xnu_patches.py --check    only says which differ; exit 1 if any does
  python3 -I tools/xnu_patches.py --tree T   also puts the changed files into a source tree that is patched already

A new file in a patch is one block of lines that all begin with +. Everything else in the patches is left as it is.
"""
import argparse
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
NEW_FILE = re.compile(rb"(?m)^\+\+\+ b/(\S+)[^\n]*\n(@@ -0,0 \+1(?:,\d+)? @@[^\n]*\n((?:\+[^\n]*\n)+))")


def main():
    args = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    args.add_argument("--check", action="store_true")
    args.add_argument("--tree", type=pathlib.Path)
    args = args.parse_args()
    sources = {p.name: p for d in ("a72", "graphics", "sandbox") for p in (ROOT / "xnu" / d).iterdir() if p.is_file()}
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
            lines = text.splitlines(keepends=True)
            new = b"@@ -0,0 +1,%d @@\n" % len(lines) + b"".join(b"+" + line for line in lines)
            if new == m[2] or m[3] == new.split(b"\n", 1)[1]:
                return m[0]
            changed += 1
            print(f"{patch.name}: {source.relative_to(ROOT).as_posix()} {'differs' if args.check else 'taken over'}")
            if args.tree and not args.check and (args.tree / path).exists():        # else the patch itself brings it
                (args.tree / path).write_bytes(text)
            return m[0][: m.start(2) - m.start(0)] + new

        new = NEW_FILE.sub(block, old)
        if new != old and not args.check:
            patch.write_bytes(new)
    print(f"{changed} files differ" if args.check else f"{changed} files taken over")
    return 1 if args.check and changed else 0


if __name__ == "__main__":
    sys.exit(main())
