#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Take services out of a XNU root: from launchd's cache and from /System/Library/LaunchDaemons.

    launchd_off.py LIST CACHE-IN CACHE-OUT      write the cache without them
    launchd_off.py LIST CACHE-IN --files        print the paths of their property lists

Before LIST, for the image with the graphical login (docs/M13-macos-gui.md):
    --keep LABEL            leave this one in although the list names it
    --env LABEL NAME=VALUE  start it with this environment variable, and its output on the console
    --any-version           the list is for another XNU: names that are not there are no error
    --plists DIR            write the property lists of the services so changed to DIR

LIST: one label or file name per line without "com.apple.", then an optional reason. launchd starts system services
from /System/Library/xpc/launchd.plist, but also looks at the directory, so both have to change.
"""
import plistlib
import sys


def main(listing, source, out, keep=(), env=(), plists=None, any_version=False):
    with open(listing, encoding="utf-8") as f:
        lines = [l.split() for l in f]
    off = {"com.apple." + l[0] for l in lines if l and not l[0].startswith("#")} - {"com.apple." + k for k in keep}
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
    if missing and not any_version:
        sys.exit("no such service: " + " ".join(sorted(missing)))
    if out == "--files":
        print("\n".join(sorted(found)))
        return
    for k in found:
        del daemons[k]
    for label, setting in env:
        path = f"/System/Library/LaunchDaemons/com.apple.{label}.plist"
        name, _, value = setting.partition("=")
        daemons[path].setdefault("EnvironmentVariables", {})[name] = value
        daemons[path]["StandardOutPath"] = daemons[path]["StandardErrorPath"] = "/dev/console"
        daemons[path].pop("_Conclave", None)            # there is no secure kernel to start one
        if plists:
            with open(f"{plists}/com.apple.{label}.plist", "wb") as f:
                plistlib.dump(daemons[path], f)
    with open(out, "wb") as f:
        plistlib.dump(cache, f, fmt=plistlib.FMT_BINARY, sort_keys=False)
    print(f"{len(found)} services left out, {len(daemons)} entries remain")


if __name__ == "__main__":
    args, options = sys.argv[1:], {"keep": [], "env": [], "plists": None, "any_version": False}
    while args and args[0].startswith("--"):
        if args[0] == "--keep":
            options["keep"].append(args[1])
        elif args[0] == "--env":
            options["env"].append((args[1], args[2]))
            del args[0]
        elif args[0] == "--plists":
            options["plists"] = args[1]
        elif args[0] == "--any-version":
            options["any_version"] = True
            del args[0]
            continue
        else:
            sys.exit(__doc__)
        del args[:2]
    if len(args) != 3:
        sys.exit(__doc__)
    main(*args, **options)
