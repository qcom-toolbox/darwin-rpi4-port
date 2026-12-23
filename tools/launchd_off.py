#!/usr/bin/env python3
"""Take services out of a XNU root: from launchd's cache and from /System/Library/LaunchDaemons.

    launchd_off.py LIST CACHE-IN CACHE-OUT      write the cache without them
    launchd_off.py LIST CACHE-IN --files        print the paths of their property lists

LIST: one label or file name per line without "com.apple.", then an optional reason. launchd starts system services
from /System/Library/xpc/launchd.plist, but also looks at the directory, so both have to change.
"""
import plistlib
import sys


def main(listing, source, out):
    with open(listing, encoding="utf-8") as f:
        lines = [l.split() for l in f]
    off = {"com.apple." + l[0] for l in lines if l and not l[0].startswith("#")}
    with open(source, "rb") as f:
        cache = plistlib.load(f)
    daemons = cache["LaunchDaemons"]
    found, seen = [], set()
    for k, v in daemons.items():
        names = {v.get("Label"), k.split("/")[-1].removesuffix(".plist")} & off
        if names and "/LaunchDaemons/" in k:
            found.append(k)
            seen |= names
    missing = off - seen
    if missing:
        sys.exit("no such service: " + " ".join(sorted(missing)))
    if out == "--files":
        print("\n".join(sorted(found)))
        return
    for k in found:
        del daemons[k]
    with open(out, "wb") as f:
        plistlib.dump(cache, f, fmt=plistlib.FMT_BINARY, sort_keys=False)
    print(f"{len(found)} services left out, {len(daemons)} entries remain")


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
