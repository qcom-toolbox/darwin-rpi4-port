#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""
Pack kernels, an optional RAM disk and optional boot-args into a pieboot
bundle, the initrd that pieboot loads.

usage: mkbundle.py -o OUT -k KERNEL [-k ...] [--default NAME] [-r RAMDISK] [-a "boot-args"]
                   [-s "NAME=TITLE: boot-args" -s ... [--start NAME] [--timeout SECONDS]]

A kernel is either a plain path (a bundle with one kernel, version 1) or
NAME=PATH[:COMPAT:COMPAT...][+FEATURE,FEATURE...]: one of several kernels,
for the boards whose device tree has one of those root compatibles and
whose CPU has those features (16k: the 16K translation granule; lse: LSE
atomics; pan: PAN). pieboot picks the first kernel that fits, else the
default (--default, or the first kernel without compatibles, or the
first), unless the boot-arg pieboot-kernel=NAME names one.

  mkbundle.py -o xnu.bundle \\
      -k bcm2712=kernel.development.bcm2712:brcm,bcm2712+16k,lse,pan \\
      -k bcm2711=kernel.development.bcm2711 -r root.hfs

Systems (American Pi(e)): with -s twice or more, a menu asks which one to
start (menu.c). They share the kernels and the -a arguments and add their
own; --start names the one that starts by itself after --timeout seconds
(default: the first, 10 s; 0 starts it without asking).

  mkbundle.py -o xnu.bundle -k kernel.development.bcm2711 -a "serial=3" \\
      -s "macos26=XNU 26.5: rd=disk0s4" \\
      -s "macos12=XNU 12.6: rd=disk0s2 macos12=1" --start macos26

Layout (little-endian), as parsed by main.c:
  char magic[8] = "PIEBUNDL"; u32 version; u32 count;
  count x { char name[16]; u64 offset; u64 size; }
  payloads, each 16 KB-aligned from the start of the bundle.
Version 1 has one entry "kernel". Version 2 has "kernel.NAME" entries and
"kernels", a text table of one line per kernel in matching order:
  NAME FEATURES COMPAT...       (FEATURES "-" when none)
and a last line "default NAME".
With systems there is an entry "systems", a text table:
  timeout SECONDS / default NAME / system<TAB>NAME<TAB>TITLE<TAB>BOOT-ARGS
where BOOT-ARGS is complete (-a's and its own). "bootargs" then holds the
default system's, so a boot loader without the menu starts that one.
"""
import argparse
import re
import struct

MAGIC = b"PIEBUNDL"
ALIGN = 0x4000
FEATURES = {"16k", "lse", "pan"}
# As in menu.h and boot_args.h.
SYSTEMS_MAX, NAME_MAX, TITLE_MAX, SECONDS_MAX, LINE_MAX = 9, 15, 40, 600, 1023


def align(n):
    return (n + ALIGN - 1) & ~(ALIGN - 1)


def parse_kernel(spec):
    """NAME=PATH[:COMPAT:...][+FEATURE,...] -> (name, path, compats, features)."""
    m = re.fullmatch(r"([A-Za-z0-9_-]+)=([^:+]+)(?::([^+]*))?(?:\+(.*))?", spec)
    if not m:
        raise SystemExit("mkbundle: bad kernel %r (NAME=PATH[:COMPAT:...][+FEATURE,...])" % spec)
    name, path, compats, feats = m.groups()
    if len(name) > 16 - len("kernel."):
        raise SystemExit("mkbundle: kernel name %r longer than 9 characters" % name)
    compats = [c for c in (compats or "").split(":") if c]
    feats = [f for f in (feats or "").split(",") if f]
    for f in feats:
        if f not in FEATURES:
            raise SystemExit("mkbundle: unknown CPU feature %r (known: %s)" % (f, ", ".join(sorted(FEATURES))))
    return name, path, compats, feats


def parse_system(spec, common):
    """NAME=TITLE: BOOT-ARGS -> (name, title, common and own boot-args)."""
    m = re.fullmatch(r"([A-Za-z0-9_-]+)=([ -9;-~]+):([ -~]*)", spec)
    if not m:
        raise SystemExit("mkbundle: bad system %r (NAME=TITLE: BOOT-ARGS, in plain ASCII, no colon in the title)" % spec)
    name, title, own = m[1], m[2].strip(), m[3].strip()
    if len(name) > NAME_MAX or not 0 < len(title) <= TITLE_MAX:
        raise SystemExit("mkbundle: system %r: the name may have %d characters, the title 1 to %d" % (name, NAME_MAX, TITLE_MAX))
    line = " ".join(x for x in (own, common) if x)
    if len(line) > LINE_MAX:
        raise SystemExit("mkbundle: system %r: %d characters of boot-args; the kernel takes %d, with the device tree's" %
                         (name, len(line), LINE_MAX))
    return name, title, line


def main():
    ap = argparse.ArgumentParser(description=__doc__.strip().splitlines()[0])
    ap.add_argument("-o", "--output", required=True)
    ap.add_argument("-k", "--kernel", action="append", required=True,
                    help="Mach-O kernel, or NAME=PATH[:COMPAT:...][+FEATURE,...] (repeatable)")
    ap.add_argument("--default", help="the kernel for boards no other kernel matches")
    ap.add_argument("-r", "--ramdisk", help="RAM disk image (becomes md0)")
    ap.add_argument("-a", "--bootargs", help="appended to the FDT bootargs")
    ap.add_argument("-s", "--system", action="append", default=[], metavar="NAME=TITLE: BOOT-ARGS",
                    help="one of several systems for the menu, with the boot-args only it gets (repeatable)")
    ap.add_argument("--start", metavar="NAME", help="the system that starts by itself (default: the first)")
    ap.add_argument("--timeout", type=int, metavar="SECONDS", help="how long the menu waits (default 10; 0: no menu)")
    args = ap.parse_args()

    common = (args.bootargs or "").strip()
    systems = [parse_system(s, common) for s in args.system]
    if not systems and (args.start or args.timeout is not None):
        raise SystemExit("mkbundle: --start and --timeout need systems (-s)")
    if systems:
        names = [s[0] for s in systems]
        start = args.start or names[0]
        timeout = 10 if args.timeout is None else args.timeout
        if len(set(names)) != len(names) or len(names) > SYSTEMS_MAX:
            raise SystemExit("mkbundle: system names repeat, or more than %d systems" % SYSTEMS_MAX)
        if start not in names:
            raise SystemExit("mkbundle: no system named %r" % start)
        if not 0 <= timeout <= SECONDS_MAX:
            raise SystemExit("mkbundle: --timeout takes 0 to %d seconds" % SECONDS_MAX)
        if any(c not in map(chr, range(32, 127)) for c in common):
            raise SystemExit("mkbundle: boot-args with systems must be plain ASCII on one line")
        common = systems[names.index(start)][2]

    entries = []
    if len(args.kernel) == 1 and "=" not in args.kernel[0]:
        version = 1
        with open(args.kernel[0], "rb") as f:
            entries.append(("kernel", f.read()))
    else:
        version = 2
        kernels = [parse_kernel(k) for k in args.kernel]
        names = [k[0] for k in kernels]
        if len(set(names)) != len(names):
            raise SystemExit("mkbundle: kernel names repeat")
        default = args.default or next((k[0] for k in kernels if not k[2]), names[0])
        if default not in names:
            raise SystemExit("mkbundle: no kernel named %r" % default)
        table = ""
        for name, path, compats, feats in kernels:
            with open(path, "rb") as f:
                entries.append(("kernel." + name, f.read()))
            table += "%s %s %s\n" % (name, ",".join(feats) or "-", " ".join(compats))
        table += "default %s\n" % default
        entries.append(("kernels", table.encode() + b"\0"))
    if args.ramdisk:
        with open(args.ramdisk, "rb") as f:
            entries.append(("ramdisk", f.read()))
    if common:
        entries.append(("bootargs", common.encode() + b"\0"))
    if systems:
        table = "timeout %d\ndefault %s\n" % (timeout, start)
        table += "".join("system\t%s\t%s\t%s\n" % s for s in systems)
        entries.append(("systems", table.encode() + b"\0"))

    offset = align(16 + 32 * len(entries))
    placed = []
    for name, data in entries:
        placed.append((name, data, offset))
        offset = align(offset + len(data))

    with open(args.output, "wb") as out:
        out.write(MAGIC + struct.pack("<II", version, len(placed)))
        for name, data, off in placed:
            out.write(struct.pack("<16sQQ", name.encode(), off, len(data)))
        for _, data, off in placed:
            out.seek(off)
            out.write(data)
        out.truncate(offset)


if __name__ == "__main__":
    main()
