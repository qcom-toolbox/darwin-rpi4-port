#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Owners of the files and folders that XNU's services keep their state in. Unpacking an image as root loses them.
On the PC:  7z l -slt IMAGE.dmg System/Library/Templates/Data | python3 tools/mac_owners.py list > owners      (the owner's own XNU)
On the Mac: python3 mac_owners.py check|repair owners [ROOT]     as root; "repair" prints what was there before, for the way back"""
import os, stat, sys

TOP = "System/Library/Templates/Data"


def listed(lines):
    e = {}
    for line in lines:
        key, _, value = line.rstrip("\n").partition(" = ")
        if key == "Path":
            e = {}
        e[key] = value
        if key == "Alternate Stream" and value != "+" and e["Path"].startswith(TOP + "/"):
            if (e["User ID"], e["Group ID"]) != ("0", "0"):
                yield f"{e['User ID']}:{e['Group ID']} {e['Path'][len(TOP):]}"


def main(what, *rest):
    if what == "list":
        print("\n".join(listed(sys.stdin)))
        return 0
    assert what in ("check", "repair") and rest
    root, wrong, right, gone = rest[1].rstrip("/") if len(rest) > 1 else "", 0, 0, 0
    for line in open(rest[0], encoding="utf-8"):
        owner, _, path = line.rstrip("\n").partition(" ")
        uid, gid = map(int, owner.split(":"))
        try:
            s = os.lstat(root + path)
        except FileNotFoundError:
            gone += 1
            continue
        if (s.st_uid, s.st_gid) == (uid, gid):
            right += 1
            continue
        wrong += 1
        print(f"{s.st_uid}:{s.st_gid} {path}")
        if what == "repair":
            os.chown(root + path, uid, gid, follow_symlinks=False)
            if not stat.S_ISLNK(s.st_mode):
                os.chmod(root + path, stat.S_IMODE(s.st_mode))      # chown takes the set-user-id bits away
    print(f"right {right}, wrong {wrong}{' and repaired' if what == 'repair' else ''}, not there {gone}", file=sys.stderr)
    return what == "check" and wrong > 0


sys.exit(main(*sys.argv[1:]))
